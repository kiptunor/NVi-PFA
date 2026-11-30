-- ---------------------------------------------------------------------------
-- Shader build helper
--
-- Port of src/render/SDL_gpu/shaders/build_shaders.sh.
--
-- Shader sources use named entry functions (NoteVS, KeyboardFS, ...). glslang
-- requires main(), so a temporary copy with main() is compiled, then the
-- SPIR-V entry point name is patched back to the original function name.
-- Storage-buffer decorations are also normalized to Vulkan's StorageBuffer
-- storage class.
--
-- Generated files default to:
--   src/render/SDL_gpu/shaders/spv_out/*.spv
--   src/render/SDL_gpu/shaders/spv_headers/*.h
-- ---------------------------------------------------------------------------

local shader_jobs = {}

-- Public so it is exported by xmake's module loader and can be called from
-- xmake.lua to add extra shader jobs before shader_build_run().
function shader_build(...)
    for _, cfg in ipairs({...}) do
        table.insert(shader_jobs, cfg)
    end
end


-- Executed from the build sandbox (before_build), where io/os.execv are available.
function shader_build_run(projectdir)
    projectdir = projectdir or os.projectdir()
    local shader_dir = path.join(projectdir, "src/render/SDL_gpu/shaders")
    local spv_dir    = path.join(shader_dir, "spv_out")
    local hdr_dir    = path.join(shader_dir, "spv_headers")

    if not os.isdir(spv_dir) then
        os.mkdir(spv_dir)
    end
    if not os.isdir(hdr_dir) then
        os.mkdir(hdr_dir)
    end

    local glslang = os.getenv("GLSLANG_VALIDATOR") or "glslangValidator"
    local spirv_dis = os.getenv("SPIRV_DIS") or "spirv-dis"
    local spirv_as  = os.getenv("SPIRV_AS")  or "spirv-as"
    local spirv_val = os.getenv("SPIRV_VAL") or "spirv-val"

    local function fail(message)
        assert(false, message)
    end

    local function has_entries(tbl)
        for _ in pairs(tbl) do
            return true
        end
        return false
    end

    local function read_file(filename)
        if not os.isfile(filename) then
            fail("shader_build: cannot read " .. filename)
        end
        local data = io.readfile(filename)
        if not data then
            fail("shader_build: cannot read " .. filename)
        end
        return data
    end

    local function read_binary(filename)
        if not os.isfile(filename) then
            fail("shader_build: cannot read " .. filename)
        end
        local data = io.readfile(filename, {encoding = "binary"})
        if not data then
            fail("shader_build: cannot read " .. filename)
        end
        return data
    end

    local function write_if_changed(filename, data)
        local old = nil
        if os.isfile(filename) then
            old = io.readfile(filename)
        end
        if old ~= data then
            io.writefile(filename, data)
        end
    end

    local function write_binary_if_changed(filename, data)
        local old = nil
        if os.isfile(filename) then
            old = io.readfile(filename, {encoding = "binary"})
        end
        if old ~= data then
            io.writefile(filename, data, {encoding = "binary"})
        end
    end

    local function run(program, args, what)
        local code = os.execv(program, args)
        if code ~= 0 then
            fail(("shader_build: %s failed with exit code %s"):format(
                what or program, tostring(code)))
        end
    end

    local function split_lines(text)
        local lines = {}
        local start = 1
        while true do
            local nl = text:find("\n", start, true)
            if not nl then
                lines[#lines + 1] = text:sub(start)
                break
            end
            lines[#lines + 1] = text:sub(start, nl - 1)
            start = nl + 1
        end
        return lines
    end

    local function map_lines(text, fn)
        local lines = split_lines(text)
        for i, line in ipairs(lines) do
            lines[i] = fn(line)
        end
        return table.concat(lines, "\n") .. "\n"
    end

    local function escape_pattern(value)
        return (value:gsub("([^%w])", "%%%1"))
    end

    -- Port of the SPIR-V textual patch in build_shaders.sh.
    local function patch_spirv(text, func)
        local function restore_entry(stage)
            text = text:gsub(
                '(OpEntryPoint%s+' .. stage .. '%s+%%[%w_]+%s+)"main"',
                function(prefix)
                    return prefix .. '"' .. func .. '"'
                end, 1)
        end

        restore_entry("Vertex")
        restore_entry("Fragment")

        local ssbo_structs = {}
        for id in text:gmatch("OpDecorate%s+(%%[%w_]+)%s+BufferBlock") do
            ssbo_structs[id] = true
        end

        if not has_entries(ssbo_structs) then
            return text
        end

        text = text:gsub("BufferBlock", "Block")

        if not text:find("SPV_KHR_storage_buffer_storage_class", 1, true) then
            local lines = split_lines(text)
            local insert_at = 0
            for i, line in ipairs(lines) do
                if line:match("^%s*OpCapability%s")
                    or line:match("^%s*OpExtension%s") then
                    insert_at = i
                end
            end
            table.insert(lines, insert_at + 1,
                '               OpExtension "SPV_KHR_storage_buffer_storage_class"')
            text = table.concat(lines, "\n") .. "\n"
        end

        local type_defs = {}
        for line in (text .. "\n"):gmatch("([^\n]*)\n") do
            local id, _op, rest = line:match(
                "^%s*(%%[%w_]+)%s*=%s*(OpType[%w_]+)%s*(.*)$")
            if id then
                local refs = {}
                for ref in rest:gmatch("%%[%w_]+") do
                    refs[#refs + 1] = ref
                end
                type_defs[id] = refs
            end
        end

        local reachable = {}
        for id in pairs(ssbo_structs) do
            reachable[id] = true
        end

        local changed = true
        while changed do
            changed = false
            local ids = {}
            for id in pairs(reachable) do
                ids[#ids + 1] = id
            end
            for _, id in ipairs(ids) do
                local refs = type_defs[id]
                if refs then
                    for _, ref in ipairs(refs) do
                        if not reachable[ref] then
                            reachable[ref] = true
                            changed = true
                        end
                    end
                end
            end
        end

        local uniform_ptrs = {}
        for line in (text .. "\n"):gmatch("([^\n]*)\n") do
            local id, pointee = line:match(
                "^%s*(%%[%w_]+)%s*=%s*OpTypePointer%s+Uniform%s+(%%[%w_]+)%s*$")
            if id and reachable[pointee] then
                uniform_ptrs[id] = pointee
            end
        end

        local ssbo_vars = {}
        local var_ptr = {}
        for line in (text .. "\n"):gmatch("([^\n]*)\n") do
            local var, ptr = line:match(
                "^%s*(%%[%w_]+)%s*=%s*OpVariable%s+(%%[%w_]+)%s+Uniform%s*$")
            if var then
                var_ptr[var] = ptr
                if uniform_ptrs[ptr] then
                    ssbo_vars[var] = true
                end
            end
        end

        local chain_info = {}
        for line in (text .. "\n"):gmatch("([^\n]*)\n") do
            local res, ptype, base = line:match(
                "^%s*(%%[%w_]+)%s*=%s*OpInBoundsAccessChain%s+(%%[%w_]+)%s+(%%[%w_]+)")
            if not res then
                res, ptype, base = line:match(
                    "^%s*(%%[%w_]+)%s*=%s*OpAccessChain%s+(%%[%w_]+)%s+(%%[%w_]+)")
            end
            if res then
                chain_info[#chain_info + 1] = {res = res, ptype = ptype, base = base}
            end
        end

        local ssbo_derived = {}
        for var in pairs(ssbo_vars) do
            ssbo_derived[var] = true
        end

        changed = true
        while changed do
            changed = false
            for _, chain in ipairs(chain_info) do
                if ssbo_derived[chain.base] and not ssbo_derived[chain.res] then
                    ssbo_derived[chain.res] = true
                    changed = true
                end
            end
        end

        local ssbo_use = {}
        local nonssbo_use = {}
        for var, ptr in pairs(var_ptr) do
            if uniform_ptrs[ptr] then
                if ssbo_vars[var] then
                    ssbo_use[ptr] = true
                else
                    nonssbo_use[ptr] = true
                end
            end
        end
        for _, chain in ipairs(chain_info) do
            if uniform_ptrs[chain.ptype] then
                if ssbo_derived[chain.base] then
                    ssbo_use[chain.ptype] = true
                else
                    nonssbo_use[chain.ptype] = true
                end
            end
        end

        local max_id = 0
        for id in text:gmatch("%%(%d+)") do
            local value = tonumber(id)
            if value and value > max_id then
                max_id = value
            end
        end

        local next_id = max_id > 0 and (max_id + 1) or 1000
        local bound = tonumber(text:match("OpBound%s+(%d+)")) or next_id

        local split_ptrs = {}
        for ptr in pairs(ssbo_use) do
            if nonssbo_use[ptr] then
                split_ptrs[#split_ptrs + 1] = ptr
            end
        end
        table.sort(split_ptrs)

        local new_types = {}
        for _, ptr in ipairs(split_ptrs) do
            new_types[ptr] = "%" .. tostring(next_id)
            next_id = next_id + 1
        end

        if has_entries(new_types) then
            local lines = split_lines(text)
            local insert_at = 0
            for i, line in ipairs(lines) do
                if line:find("OpTypePointer", 1, true) then
                    insert_at = i
                end
            end

            for i = #split_ptrs, 1, -1 do
                local ptr = split_ptrs[i]
                table.insert(lines, insert_at + 1,
                    "         " .. new_types[ptr]
                    .. " = OpTypePointer StorageBuffer "
                    .. uniform_ptrs[ptr])
            end

            text = table.concat(lines, "\n") .. "\n"
            if next_id > bound then
                bound = next_id
            end
        end

        local only_ssbo = {}
        for ptr in pairs(ssbo_use) do
            if not nonssbo_use[ptr] then
                only_ssbo[ptr] = true
            end
        end

        text = map_lines(text, function(line)
            local id = line:match(
                "^%s*(%%[%w_]+)%s*=%s*OpTypePointer%s+Uniform%s+%%[%w_]+%s*$")
            if id and only_ssbo[id] then
                return (line:gsub("OpTypePointer%s+Uniform",
                    "OpTypePointer StorageBuffer", 1))
            end
            return line
        end)

        text = map_lines(text, function(line)
            local lead, var, mid, ptr, sep = line:match(
                "^(%s*)(%%[%w_]+)(%s*=%s*OpVariable%s+)(%%[%w_]+)(%s+)Uniform%s*$")
            if lead and ssbo_vars[var] then
                return lead .. var .. mid .. (new_types[ptr] or ptr)
                    .. sep .. "StorageBuffer"
            end
            return line
        end)

        text = map_lines(text, function(line)
            local lead, res, mid, ptype, sep, base, rest = line:match(
                "^(%s*)(%%[%w_]+)(%s*=%s*OpInBoundsAccessChain%s+)(%%[%w_]+)(%s+)(%%[%w_]+)(.*)$")
            if not lead then
                lead, res, mid, ptype, sep, base, rest = line:match(
                    "^(%s*)(%%[%w_]+)(%s*=%s*OpAccessChain%s+)(%%[%w_]+)(%s+)(%%[%w_]+)(.*)$")
            end
            if lead and ssbo_derived[base] and new_types[ptype] then
                return lead .. res .. mid .. new_types[ptype]
                    .. sep .. base .. rest
            end
            return line
        end)

        text = text:gsub("(OpBound%s+)%d+", function(prefix)
            return prefix .. tostring(bound)
        end, 1)

        return text
    end

    local function gen_header(data, symbol)
        local out = {"unsigned char " .. symbol .. "[] = {\n"}
        for i = 1, #data, 12 do
            local last = math.min(i + 11, #data)
            local line = {"  "}
            for j = i, last do
                line[#line + 1] = string.format("0x%02x", data:byte(j))
                if j < last then
                    line[#line + 1] = ", "
                end
            end
            line[#line + 1] = ",\n"
            out[#out + 1] = table.concat(line)
        end
        out[#out + 1] = "};\n"
        out[#out + 1] = "unsigned int " .. symbol .. "_len = "
            .. tostring(#data) .. ";\n"
        return table.concat(out)
    end

    local stage_names = {
        vert = "vert", vertex = "vert",
        frag = "frag", fragment = "frag",
        comp = "comp", compute = "comp",
    }

    for _, cfg in ipairs(shader_jobs) do
        local source = cfg.source
        if not source then
            fail("shader_build: missing source")
        end

        if not path.is_absolute(source) then
            if source:find("[/\\]") then
                source = path.join(projectdir, source)
            else
                source = path.join(shader_dir, source)
            end
        end

        local base = cfg.name or path.basename(source)
        local stage = cfg.type or path.extension(source):sub(2)
        stage = stage_names[stage] or stage

        if not cfg.entry_point then
            fail("shader_build: missing entry_point for " .. source)
        end

        local spv_path = path.join(spv_dir, base .. ".spv")
        local hdr_path = path.join(hdr_dir, base .. ".h")
        local symbol = base .. "_raw"

        local tmp_glsl = os.tmpfile()
        local tmp_spv = os.tmpfile()
        local tmp_dis = os.tmpfile()

        local text = read_file(source)
        local old_entry = "void " .. cfg.entry_point .. "()"
        local start_pos, end_pos = text:find(old_entry, 1, true)
        if not start_pos then
            fail(("shader_build: entry function %s not found in %s"):format(
                old_entry, source))
        end

        text = text:sub(1, start_pos - 1) .. "void main()"
            .. text:sub(end_pos + 1)
        io.writefile(tmp_glsl, text)

        run(glslang, {"-V", "--target-env", "vulkan1.0",
            "-S", stage, "-o", tmp_spv, tmp_glsl},
            "glslangValidator (" .. source .. ")")

        run(spirv_dis, {tmp_spv, "-o", tmp_dis},
            "spirv-dis (" .. source .. ")")

        local disassembly = read_file(tmp_dis)
        disassembly = patch_spirv(disassembly, cfg.entry_point)
        io.writefile(tmp_dis, disassembly)

        run(spirv_as, {tmp_dis, "-o", tmp_spv},
            "spirv-as (" .. source .. ")")

        run(spirv_val, {tmp_spv},
            "spirv-val (" .. source .. ")")

        local spv_data = read_binary(tmp_spv)
        write_binary_if_changed(spv_path, spv_data)

        if cfg.gen_header ~= false then
            write_if_changed(hdr_path, gen_header(spv_data, symbol))
        end

        os.rm(tmp_glsl)
        os.rm(tmp_spv)
        os.rm(tmp_dis)
    end
end