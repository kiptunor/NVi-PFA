add_rules("mode.debug", "mode.release", "plugin.compile_commands.autoupdate")



add_requires("sdl3",       {system = true})
add_requires("sdl3-image", {system = true})
add_requires("ffmpeg",     {system = true})





set_toolchains("clang")



target("nvi-pfa-ksr")
    
    set_kind("binary")
    add_packages("sdl3", "sdl3-image", "ffmpeg")

    before_build(function (target)
        local shaders = import("shader_build_script.shader_build", {
            rootdir = os.projectdir(),
            anonymous = true,
        })
        
        shaders.shader_build(
            { source = "src/render/SDL_gpu/shaders/note_vs.glsl",     type = "vert", entry_point = "NoteVS",     gen_header = true },
            { source = "src/render/SDL_gpu/shaders/note_fs.glsl",     type = "frag", entry_point = "NoteFS",     gen_header = true },
            { source = "src/render/SDL_gpu/shaders/keyboard_vs.glsl", type = "vert", entry_point = "KeyboardVS", gen_header = true },
            { source = "src/render/SDL_gpu/shaders/keyboard_fs.glsl", type = "frag", entry_point = "KeyboardFS", gen_header = true },
            { source = "src/render/SDL_gpu/shaders/bg_vs.glsl",       type = "vert", entry_point = "BgVS",       gen_header = true },
            { source = "src/render/SDL_gpu/shaders/bg_fs.glsl",       type = "frag", entry_point = "BgFS",       gen_header = true },
            { source = "src/render/SDL_gpu/shaders/bg_grid_vs.glsl",  type = "vert", entry_point = "BgGridVS",     gen_header = true },
            { source = "src/render/SDL_gpu/shaders/bg_grid_fs.glsl",  type = "frag", entry_point = "BgGridFS",     gen_header = true }
        )
        shaders.shader_build_run(os.projectdir())
    end)

    add_includedirs(
        "extern/kasaria/",
        "extern/imgui/",
        "extern/imgui/extra",
        "extern/"
    )

    add_files(
        "extern/imgui/backend_render/*.cpp",
        "extern/imgui/*.cpp",
        "extern/imgui/extra/file_dlg/*.cpp",
        "extern/imgui/extra/*.cpp",
        "src/audio/*.cpp",
        "src/config/*.cpp",
        "src/nv_midi/*.cpp",
        "src/render/*.cpp",
        "src/render/SDLRenderer/*.cpp",
        "src/render/SDL_gpu/*.cpp",
        "src/*.cpp"
    )

    if is_plat("linux") then
        add_linkdirs("extern/lib/x86_64_linux")
        add_links("kasaria")
    end