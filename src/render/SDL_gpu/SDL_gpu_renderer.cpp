#include <algorithm>
#include <cmath>

#include <SDL3_image/SDL_image.h>

#include <backend_render/imgui_impl_sdlgpu3.h>

#include "SDL_gpu_renderer.h"

#include "shaders/spv_headers/note_fs.h"
#include "shaders/spv_headers/note_vs.h"

#include "shaders/spv_headers/keyboard_vs.h"
#include "shaders/spv_headers/keyboard_fs.h"

#include "shaders/spv_headers/bg_vs.h"
#include "shaders/spv_headers/bg_fs.h"

#include "shaders/spv_headers/bg_grid_vs.h"
#include "shaders/spv_headers/bg_grid_fs.h"

#include "../../globals.h"
#include "../../logger.h"
#include "../ui.h"











SDL_GPUDevice* SDL_GPURenderer::device = nullptr;
SDL_GPUTexture* SDL_GPURenderer::swapchainTexture = nullptr;

SDL_GPURenderer::SDL_GPURenderer(SDL_Window *window)
{
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL | SDL_GPU_SHADERFORMAT_METALLIB | SDL_GPU_SHADERFORMAT_MSL , true, NULL);

    if(!device)
    {
        Log::error("Failed to create GPU device!!!");
        return;
    }

    if(!SDL_ClaimWindowForGPUDevice(device, window))
    {
        Log::error("Failed to attach GPU device to window!!!");
        return;
    }

    current_window = window;

    target_format = SDL_GetGPUSwapchainTextureFormat(device, window);
    if(target_format == SDL_GPU_TEXTUREFORMAT_INVALID)
    {
        Log::error("Failed to get GPU swapchain texture format!!!");
        SDL_ReleaseWindowFromGPUDevice(device, current_window);
        SDL_DestroyGPUDevice(device);
        device         = nullptr;
        current_window = nullptr;
        return;
    }
    
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if(!SDL_WindowSupportsGPUPresentMode(device, window, mode) && SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPU_PRESENTMODE_IMMEDIATE))
        mode = SDL_GPU_PRESENTMODE_IMMEDIATE;

    if(!SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode))
    {
        Log::error("", "Failed to set initial GPU present mode: %s", SDL_GetError());
        mode = SDL_GPU_PRESENTMODE_VSYNC;
    }

    SDL_GPUGraphicsPipelineCreateInfo pci{};
    // NoteVS uses 2 storage buffers (Notes, KeyGeom) and 1 uniform buffer.
    pci.vertex_shader   = LoadShaderRaw(device, note_vs_raw, note_vs_raw_len, SDL_GPU_SHADERSTAGE_VERTEX, "NoteVS", 0, 2, 1);
    // NoteFS currently only uses interpolated inputs.
    pci.fragment_shader = LoadShaderRaw(device, note_fs_raw, note_fs_raw_len, SDL_GPU_SHADERSTAGE_FRAGMENT, "NoteFS", 0, 0, 0);
    pci.primitive_type  = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    
    // No traditional vertex input if using storage buffer + SV_VertexID/SV_InstanceID.
    pci.vertex_input_state.num_vertex_buffers = 0;
    pci.vertex_input_state.num_vertex_attributes = 0;
    
    SDL_GPUColorTargetDescription ctd{};
    ctd.format                            = SDL_GetGPUSwapchainTextureFormat(device, window);
    ctd.blend_state.enable_blend          = true;
    ctd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ctd.blend_state.color_blend_op        = SDL_GPU_BLENDOP_ADD;
    ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ctd.blend_state.alpha_blend_op        = SDL_GPU_BLENDOP_ADD;
    ctd.blend_state.color_write_mask      = 0xF;
    
    pci.target_info.num_color_targets = 1;
    pci.target_info.color_target_descriptions = &ctd;
    
    notePipeline = SDL_CreateGPUGraphicsPipeline(device, &pci);
    
    if(!notePipeline)
        Log::error("", "Failed to create graphics pipeline for notes: %s", SDL_GetError());


    kbStateBuffer = [&]{
        SDL_GPUBufferCreateInfo bci{};
        bci.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        bci.size  = sizeof(KbKeyStateGpu) * 128;
        return SDL_CreateGPUBuffer(device, &bci);
    }();
    {
        SDL_GPUTransferBufferCreateInfo tci{};
        tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tci.size  = sizeof(KbKeyStateGpu) * 128;
        kbStateTransfer = SDL_CreateGPUTransferBuffer(device, &tci);
    }

    // Piano Keyboard
    SDL_GPUShader* kbVS = LoadShaderRaw(device, keyboard_vs_raw, keyboard_vs_raw_len, SDL_GPU_SHADERSTAGE_VERTEX, "KeyboardVS", 0, 1, 1);
    SDL_GPUShader* kbFS = LoadShaderRaw(device, keyboard_fs_raw, keyboard_fs_raw_len, SDL_GPU_SHADERSTAGE_FRAGMENT, "KeyboardFS", 0, 0, 0);


    SDL_GPUGraphicsPipelineCreateInfo kbPci{};
    kbPci.vertex_shader                            = kbVS;
    kbPci.fragment_shader                          = kbFS;
    kbPci.primitive_type                           = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    kbPci.vertex_input_state.num_vertex_buffers    = 0;
    kbPci.vertex_input_state.num_vertex_attributes = 0;
    kbPci.target_info.num_color_targets            = 1;
    kbPci.target_info.color_target_descriptions    = &ctd;
    kbPipeline                                     = SDL_CreateGPUGraphicsPipeline(device, &kbPci);

    SDL_ReleaseGPUShader(device, kbVS);
    SDL_ReleaseGPUShader(device, kbFS);


    SDL_GPUShader* bgVS = LoadShaderRaw(device, bg_vs_raw, bg_vs_raw_len, SDL_GPU_SHADERSTAGE_VERTEX, "BgVS", 0, 0, 0);
    SDL_GPUShader* bgFS = LoadShaderRaw(device, bg_fs_raw, bg_fs_raw_len, SDL_GPU_SHADERSTAGE_FRAGMENT, "BgFS", 1, 0, 0);
    
    SDL_GPUColorTargetDescription bgCtd{};
    bgCtd.format = target_format;
    
    SDL_GPUGraphicsPipelineCreateInfo bgPci{};
    bgPci.vertex_shader                         = bgVS;
    bgPci.fragment_shader                       = bgFS;
    bgPci.primitive_type                        = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    bgPci.target_info.num_color_targets         = 1;
    bgPci.target_info.color_target_descriptions = &bgCtd;
    
    bg_img_pipeline = SDL_CreateGPUGraphicsPipeline(device, &bgPci);
    
    SDL_ReleaseGPUShader(device, bgVS);
    SDL_ReleaseGPUShader(device, bgFS);
    
    if(!bg_img_pipeline)
        Log::error("", "Failed to create bg pipeline for background image: %s", SDL_GetError());

    // Background grid (vertical lines + horizontal measure lines).
    SDL_GPUShader* gridVS = LoadShaderRaw(device, bg_grid_vs_raw, bg_grid_vs_raw_len, SDL_GPU_SHADERSTAGE_VERTEX, "BgGridVS", 0, 1, 1);
    SDL_GPUShader* gridFS = LoadShaderRaw(device, bg_grid_fs_raw, bg_grid_fs_raw_len, SDL_GPU_SHADERSTAGE_FRAGMENT, "BgGridFS", 0, 0, 0);
    
    SDL_GPUGraphicsPipelineCreateInfo gridPci{};
    gridPci.vertex_shader                            = gridVS;
    gridPci.fragment_shader                          = gridFS;
    gridPci.primitive_type                           = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    gridPci.vertex_input_state.num_vertex_buffers    = 0;
    gridPci.vertex_input_state.num_vertex_attributes = 0;
    gridPci.target_info.num_color_targets            = 1;
    gridPci.target_info.color_target_descriptions    = &ctd;
    
    gridPipeline = SDL_CreateGPUGraphicsPipeline(device, &gridPci);
    
    SDL_ReleaseGPUShader(device, gridVS);
    SDL_ReleaseGPUShader(device, gridFS);
    
    if(!gridPipeline)
        Log::error("", "Failed to create graphics pipeline for background grid: %s", SDL_GetError());

    is_init     = true;
    draw_bg_img = false;
}

SDL_GPURenderer::~SDL_GPURenderer()
{
    if(device)
    {
        SDL_WaitForGPUIdle(device);

        if(noteBuffer)
        {
            SDL_ReleaseGPUBuffer(device, noteBuffer);
            noteBuffer = nullptr;
        }

        if(noteTransfer)
        {
            SDL_ReleaseGPUTransferBuffer(device, noteTransfer);
            noteTransfer = nullptr;
        }

        if(keyGeomBuffer)
        {
            SDL_ReleaseGPUBuffer(device, keyGeomBuffer);
            keyGeomBuffer = nullptr;
        }

        if(notePipeline)
        {
            SDL_ReleaseGPUGraphicsPipeline(device, notePipeline);
            notePipeline = nullptr;
        }

        if(kbPipeline)
        {
            SDL_ReleaseGPUGraphicsPipeline(device, kbPipeline);
            kbPipeline = nullptr;
        }

        if(kbStateBuffer)
        {
            SDL_ReleaseGPUBuffer(device, kbStateBuffer);
            kbStateBuffer = nullptr;
        }

        if(kbStateTransfer)
        {
            SDL_ReleaseGPUTransferBuffer(device, kbStateTransfer);
            kbStateTransfer = nullptr;
        }

        if(bg_img_pipeline)
        {
            SDL_ReleaseGPUGraphicsPipeline(device, bg_img_pipeline);
            bg_img_pipeline = nullptr;
        }
        if(bg_img_sampler)
        {
            SDL_ReleaseGPUSampler(device, bg_img_sampler);
            bg_img_sampler = nullptr;
        }
        if(bg_img_texture)
        {
            SDL_ReleaseGPUTexture(device, bg_img_texture);
            bg_img_texture = nullptr;
        }

        if(gridPipeline)
        {
            SDL_ReleaseGPUGraphicsPipeline(device, gridPipeline);
            gridPipeline = nullptr;
        }
        
        if(gridLineBuffer)
        {
            SDL_ReleaseGPUBuffer(device, gridLineBuffer);
            gridLineBuffer = nullptr;
        }
        
        if(gridLineTransfer)
        {
            SDL_ReleaseGPUTransferBuffer(device, gridLineTransfer);
            gridLineTransfer = nullptr;
        }

        if(current_window)
            SDL_ReleaseWindowFromGPUDevice(device, current_window);

        SDL_DestroyGPUDevice(device);
        device = nullptr;
    }

    current_window   = nullptr;
    swapchainTexture = nullptr;
    target_format    = SDL_GPU_TEXTUREFORMAT_INVALID;
    present_mode     = pending_present_mode = SDL_GPU_PRESENTMODE_VSYNC;
}

void SDL_GPURenderer::BuildKeyLayout(u32 winW, int keyX[128], int keyWidth[128])
{
    static const short GenKeyX[] = { 0, 12, 18, 33, 36, 54, 66, 72, 85, 90, 105, 108 };

    for(int i = 0; i < 128; ++i)
        keyX[i] = (i / 12 * 126 + GenKeyX[i % 12]) * static_cast<int>(winW) / 1350;

    for(int i = 0; i < 127; ++i)
    {
        int val;
        switch(i % 12)
        {
            case 1:
            case 3:
            case 6:
            case 8:
            case 10:
                val = static_cast<int>(winW) * 9 / 1350;
                break;
            case 4:
            case 11:
                val = keyX[i + 1] - keyX[i];
                break;
            default:
                val = keyX[i + 2] - keyX[i];
                break;
        }
        keyWidth[i] = val;
    }
    keyWidth[127] = static_cast<int>(winW) - keyX[127];
}

void SDL_GPURenderer::LoadBgImage(std::string img_path)
{
    SDL_Surface* loaded = IMG_Load(img_path.c_str());
    if(!loaded)
    {
        Log::error("", "Failed to load background image: %s", SDL_GetError());
        return;
    }

    SDL_Surface* rgba = SDL_ConvertSurface(loaded, SDL_PIXELFORMAT_ABGR8888);
    SDL_DestroySurface(loaded);
    if(!rgba)
    {
        Log::error("", "Failed to convert image surface: %s", SDL_GetError());
        return;
    }

    const u32 w = static_cast<u32>(rgba->w);
    const u32 h = static_cast<u32>(rgba->h);

    SDL_GPUTextureCreateInfo tci{};
    tci.type                 = SDL_GPU_TEXTURETYPE_2D;
    tci.format               = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM; // verify byte layout
    tci.width                = w;
    tci.height               = h;
    tci.layer_count_or_depth = 1;
    tci.num_levels           = 1;
    tci.usage                = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture* newTex   = SDL_CreateGPUTexture(device, &tci);
    
    if(!newTex)
    {
        Log::error("", "Failed to create GPU Texture: %s", SDL_GetError());
        SDL_DestroySurface(rgba);
        return;
    }

    SDL_GPUTransferBufferCreateInfo tbci{};
    tbci.usage                = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tbci.size                 = w * h * 4;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device, &tbci);
    
    if(!tb)
    {
        Log::error("", "Failed to create GPU transfer buffer: %s", SDL_GetError());
        SDL_ReleaseGPUTexture(device, newTex);
        SDL_DestroySurface(rgba);
        return;
    }

    auto* map = static_cast<u8*>(SDL_MapGPUTransferBuffer(device, tb, false));
    if(static_cast<u32>(rgba->pitch) == w * 4)
    {
        SDL_memcpy(map, rgba->pixels, tbci.size);
    }
    else
    {
        auto* srcBytes = static_cast<const u8*>(rgba->pixels);
        for(u32 y = 0; y < h; ++y)
            SDL_memcpy(map + y * w * 4, srcBytes + y * rgba->pitch, w * 4);
    }
    SDL_UnmapGPUTransferBuffer(device, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* copy     = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = tb;
    
    SDL_GPUTextureRegion dst{};
    dst.texture = newTex;
    dst.w = w;
    dst.h = h;
    dst.d = 1;
    SDL_UploadToGPUTexture(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tb);
    SDL_DestroySurface(rgba);

    SDL_GPUSamplerCreateInfo sci{};
    sci.min_filter     = SDL_GPU_FILTER_LINEAR;
    sci.mag_filter     = SDL_GPU_FILTER_LINEAR;
    sci.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sci.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    SDL_GPUSampler* newSampler = SDL_CreateGPUSampler(device, &sci);
    
    if(!newSampler)
    {
        Log::error("", "Failed to create GPU sampler: %s", SDL_GetError());
        SDL_WaitForGPUIdle(device); // ensure upload cmd finished before releasing newTex
        SDL_ReleaseGPUTexture(device, newTex);
        return;
    }

    // Replace old resources safely: no in-flight cmd buffer may reference them.
    SDL_WaitForGPUIdle(device);

    if(bg_img_sampler)
        SDL_ReleaseGPUSampler(device, bg_img_sampler);
    
    if(bg_img_texture)
        SDL_ReleaseGPUTexture(device, bg_img_texture);

    bg_img_texture = newTex;
    bg_img_sampler = newSampler;
}

void SDL_GPURenderer::RequestVSync(bool enabled)
{
    SDL_GPUPresentMode mode = enabled ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE;

    if(device && current_window && !SDL_WindowSupportsGPUPresentMode(device, current_window, mode))
        mode = SDL_GPU_PRESENTMODE_VSYNC;

    pending_present_mode = mode;
}

void SDL_GPURenderer::ApplyPendingPresentMode()
{
    if(!device || !current_window || pending_present_mode == present_mode)
        return;

    if(!SDL_SetGPUSwapchainParameters(device, current_window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, pending_present_mode))
    {
        Log::error("Failed to set GPU present mode: %s", SDL_GetError());
        pending_present_mode = present_mode;
        return;
    }

    present_mode = pending_present_mode;
}

void SDL_GPURenderer::EnsureKeyGeom(u32 winW, u32 winH)
{
    static const short GenKeyX[] = { 0, 12, 18, 33, 36, 54, 66, 72, 85, 90, 105, 108 };
    
    static const us_char KeyMap[128] = {
        0,2,4,5,7,9,11,12,14,16,17,19,21,23,24,26,
        28,29,31,33,35,36,38,40,41,43,45,47,48,50,52,53,
        55,57,59,60,62,64,65,67,69,71,72,74,76,77,79,81,
        83,84,86,88,89,91,93,95,96,98,100,101,103,105,107,108,
        110,112,113,115,117,119,120,122,124,125,127,1,3,6,8,10,
        13,15,18,20,22,25,27,30,32,34,37,39,42,44,46,49,
        51,54,56,58,61,63,66,68,70,73,75,78,80,82,85,87,
        90,92,94,97,99,102,104,106,109,111,114,116,118,121,123,126,
    };
    const f32 SharpRatio = 0.65f;

    int KeyX[128];
    int KeyWidth[128];
    
    for(int i = 0; i < 128; i++)
        KeyX[i] = (i / 12 * 126 + GenKeyX[i % 12]) * (int)winW / 1350;
    
    for(int i = 0; i < 127; i++)
    {
        int val;
        switch(i % 12)
        {
            case 1:
            case 3:
            case 6:
            case 8:
            case 10:
                val = (int)winW * 9 / 1350;
                break;
            case 4:
            case 11:
                val = KeyX[i + 1] - KeyX[i];
                break;
            default: val = KeyX[i + 2] - KeyX[i];
            break;
        }
        KeyWidth[i] = val;
    }
    KeyWidth[127] = (int)winW - KeyX[127];

    // Build geometry indexed by MIDI key number (n.key / NVnote.key).
    struct KeyGeom { f32 x, w, isSharp, pad; };
    KeyGeom geom[128]{};

    for(int displayIdx = 0; displayIdx < 128; ++displayIdx)
    {
        int midiKey = KeyMap[displayIdx]; // chromatic key index used by KeyX
        // In this codebase, NVnote.key is the MIDI note number and is used as
        // KeyMap[displayIdx] in rendering; but the note buffer stores n.key.
        // We need to index by n.key. Build both: by midiKey and also by displayIdx
        // if needed. The safest is to fill by actual MIDI key value.
    }
    // Build by MIDI key number. Invert KeyMap: displayIdx -> midiKey.
    for(int displayIdx = 0; displayIdx < 128; ++displayIdx)
    {
        int midiKey = KeyMap[displayIdx];
        int j = midiKey;
        f32 x = (f32)KeyX[j];
        f32 w;
        bool sharp = (j % 12 == 1 || j % 12 == 3 || j % 12 == 6 || j % 12 == 8 || j % 12 == 10);
        if(sharp)
        {
            f32 fNudge = 0.2f;
            int n = j % 12;
            
            if(n == 1 || n == 6)
                fNudge = 0.203f;
                
            else if(n == 3 || n == 10)
                fNudge = 0.297f;
            else if(n == 8)
                fNudge = 0.278f;
            
            x -= (f32)KeyWidth[0] * (SharpRatio / 2.0f - fNudge);
            w = (f32)KeyWidth[0] * SharpRatio;
        }
        else
            w = (f32)KeyWidth[j];
        
        if(midiKey >= 0 && midiKey < 128)
        {
            geom[midiKey].x       = x;
            geom[midiKey].w       = w;
            geom[midiKey].isSharp = sharp ? 1.0f : 0.0f;
            geom[midiKey].pad     = 0.0f;
        }
    }

    u32 size = sizeof(geom);
    if(!keyGeomBuffer)
    {
        SDL_GPUBufferCreateInfo bci{};
        bci.usage              = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        bci.size               = size;
        keyGeomBuffer          = SDL_CreateGPUBuffer(device, &bci);
        keyGeomCapacityBytes   = size;
    }

    SDL_GPUTransferBufferCreateInfo tci{};
    tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tci.size  = size;
    SDL_GPUTransferBuffer* tbuf = SDL_CreateGPUTransferBuffer(device, &tci);
    void* mapped                = SDL_MapGPUTransferBuffer(device, tbuf, false);
    SDL_memcpy(mapped, geom, size);
    SDL_UnmapGPUTransferBuffer(device, tbuf);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* copy     = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src{ tbuf, 0 };
    SDL_GPUBufferRegion dst{ keyGeomBuffer, 0, size };
    SDL_UploadToGPUBuffer(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tbuf);
}



void SDL_GPURenderer::Render()
{
    ImGui::Render();
    ImDrawData* draw_data = ImGui::GetDrawData();
    const bool is_minimized = (draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f);

    if(is_minimized)
        return;

    // Must happen before the swapchain texture is acquired for this frame.
    ApplyPendingPresentMode();
            
    SDL_GPUCommandBuffer* cmd_buf = SDL_AcquireGPUCommandBuffer(device);

    SDL_GPUTexture* target = nullptr;
    u32 width  = 0;
    u32 height = 0;
    if(!SDL_WaitAndAcquireGPUSwapchainTexture(cmd_buf, current_window, &target, &width, &height) || !target)
    {
        // No swapchain texture was acquired, so the command buffer can be
        // retired safely. Never cancel after a texture has been acquired.
        swapchainTexture = nullptr;
        SDL_SubmitGPUCommandBuffer(cmd_buf);
        return;
    }

    swapchainTexture = target;

    ConsumePendingNotes();
    EnsureKeyGeom(width, height);

    ImGui_ImplSDLGPU3_PrepareDrawData(draw_data, cmd_buf);

    SDL_GPUColorTargetInfo target_info = {
        .texture              = swapchainTexture,
        .mip_level            = 0,
        .layer_or_depth_plane = 0,
        .clear_color          = SDL_FColor { gui->clear_color.x, gui->clear_color.y, gui->clear_color.z, gui->clear_color.w },
        .load_op              = SDL_GPU_LOADOP_CLEAR,
        .store_op             = SDL_GPU_STOREOP_STORE,
        .cycle                = false
    };

    // Normal keyboard state
    for(int i = 0; i < 128; ++i)
    {
        KeyPress[i] = false;
        KeyColor[i] = 0xFFFFFFFF;
    }

    const f32 tplay = MidiPlayer ? static_cast<f32>(MidiPlayer->Tplay) : 0.0f;

    f32 tscr = static_cast<f32>(vis_Tscr);
    if(tscr <= 0.0f && gui && gui->live_note_speed > 0)
        tscr = static_cast<f32>(height) / static_cast<f32>(gui->live_note_speed);
    
    UpdateGridLines(width, height, tscr);

    // Compute active key state from notes (GPU renderer owns this state).

    // Color unpacking
    auto toABGR = [](us_int c) -> u32
    {
        u32 r = (c >> 16) & 0xFF;
        u32 g = (c >> 8) & 0xFF;
        u32 b = (c      ) & 0xFF;
        return 0xFF000000u | (b << 16) | (g << 8) | r;
    };

    const f32 minStart = tplay - maxNoteLength;
    auto scanRange = [&](u32 begin, u32 end)
    {
        if(begin >= end)
            return;

        auto itBegin = noteStarts.begin() + begin;
        auto itEnd   = noteStarts.begin() + end;
        auto lo = std::lower_bound(itBegin, itEnd, minStart);
        auto hi = std::upper_bound(itBegin, itEnd, tplay);

        for(auto it = lo; it != hi; ++it)
        {
            const size_t idx = static_cast<size_t>(it - noteStarts.begin());
            if(idx >= notes.size())
                continue;

            const auto& n = notes[idx];
            if(tplay < n.start + n.length)
            {
                u32 k = n.key;
                if(k < 128)
                {
                    KeyPress[k] = true;
                    u32 ci      = n.colorIndexFlags & 0xFFu;
                    KeyColor[k] = toABGR(live_conf.channel_colors[ci % 16]);
                }
            }
        }
    };

    scanRange(0, whiteNoteCount);
    scanRange(whiteNoteCount, noteCount);

    // Upload key state before the render pass (copy pass cannot be opened while a render pass is active).
    const bool kbReady = kbPipeline && kbStateBuffer && kbStateTransfer;
    if(kbReady && MidiPlayer->IsActive())
    {
        KbKeyStateGpu states[128];
        for(int i = 0; i < 128; ++i)
        {
            states[i].pressed = KeyPress[i] ? 1u : 0u;
            states[i].color   = KeyColor[i];
            states[i].pad0    = 0;
            states[i].pad1    = 0;
        }

        void* mapped = SDL_MapGPUTransferBuffer(device, kbStateTransfer, true);
        SDL_memcpy(mapped, states, sizeof(states));
        SDL_UnmapGPUTransferBuffer(device, kbStateTransfer);

        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd_buf);
        SDL_GPUTransferBufferLocation src{ kbStateTransfer, 0 };
        SDL_GPUBufferRegion dst{kbStateBuffer, 0, static_cast<u32>(sizeof(states))};
        SDL_UploadToGPUBuffer(copy, &src, &dst, true);
        SDL_EndGPUCopyPass(copy);
    }

    SDL_GPURenderPass* render_pass = SDL_BeginGPURenderPass(cmd_buf, &target_info, 1, nullptr);
    if(!render_pass)
    {
        Log::error("Failed to begin GPU render pass: %s", SDL_GetError());
        // Cancelling after swapchain acquisition is invalid; submit instead.
        SDL_SubmitGPUCommandBuffer(cmd_buf);
        swapchainTexture = nullptr;
        return;
    }

    // Render background image
    if(bg_img_pipeline && bg_img_texture && bg_img_sampler && draw_bg_img)
    {
        SDL_BindGPUGraphicsPipeline(render_pass, bg_img_pipeline);
        SDL_GPUTextureSamplerBinding bind{};
        bind.texture = bg_img_texture;
        bind.sampler = bg_img_sampler;
        SDL_BindGPUFragmentSamplers(render_pass, 0, &bind, 1);
        SDL_DrawGPUPrimitives(render_pass, 6, 1, 0, 0);
    }

    // Draw background grid between the background and the notes.
    if(gridPipeline && gridLineBuffer && !gridLines.empty())
    {
        GridUniforms gu{};
        gu.winW          = static_cast<f32>(width);
        gu.winH          = static_cast<f32>(height);
        gu.lineWidth     = 3.0f;
        gu.verticalCount = static_cast<f32>(verticalLineCount);
        gu.dark          = gridDark;
        gu.veryDark      = gridVeryDark;
    
        SDL_PushGPUVertexUniformData(cmd_buf, 0, &gu, sizeof(gu));
        SDL_BindGPUGraphicsPipeline(render_pass, gridPipeline);
        SDL_BindGPUVertexStorageBuffers(render_pass, 0, &gridLineBuffer, 1);
        SDL_DrawGPUPrimitives(render_pass, 6, static_cast<u32>(gridLines.size()), 0, 0);
    }

    // Draw notes before UI.
    if(notePipeline && noteBuffer && noteCount > 0 && keyGeomBuffer && MidiPlayer->IsActive())
    {
        //f32 tscr = static_cast<f32>(vis_Tscr);

        if(tscr <= 0.0f && gui && gui->live_note_speed > 0)
            tscr = static_cast<f32>(height) / static_cast<f32>(gui->live_note_speed);

        if(tscr > 0.0f)
        {
            NoteUniforms u{};
            u.tplay    = tplay;
            u.tscr     = tscr;
            u.winW     = static_cast<f32>(width);
            u.winH     = static_cast<f32>(height);
            u.pps      = static_cast<f32>(height) / tscr;
            u.kbHeight = (f32)width * 82.0f / 1000.0f;
            u.pad0     = 0.0f;
            u.pad1     = 0.0f;

            for(int i = 0; i < 16; ++i)
            {
                unsigned int c = live_conf.channel_colors[i];
                f32 r = ((c >> 16) & 0xFF) / 255.0f;
                f32 g = ((c >> 8) & 0xFF) / 255.0f;
                f32 b = (c & 0xFF) / 255.0f;
                u.colors[i] = {r, g, b, 1.0f};
            }

            SDL_PushGPUVertexUniformData(cmd_buf, 0, &u, sizeof(u));

            SDL_BindGPUGraphicsPipeline(render_pass, notePipeline);
            SDL_GPUBuffer* storageBufs[2] = { noteBuffer, keyGeomBuffer };
            SDL_BindGPUVertexStorageBuffers(render_pass, 0, storageBufs, 2);

            const f32 minStart = u.tplay - maxNoteLength;
            const f32 maxStart = u.tplay + u.tscr;

            auto drawRange = [&](u32 begin, u32 end)
            {
                if(begin >= end)
                    return;

                auto itBegin = noteStarts.begin() + begin;
                auto itEnd   = noteStarts.begin() + end;
                auto lo = std::lower_bound(itBegin, itEnd, minStart);
                auto hi = std::upper_bound(itBegin, itEnd, maxStart);

                if(lo < hi)
                {
                    u32 first = static_cast<u32>(lo - noteStarts.begin());
                    u32 count = static_cast<u32>(hi - lo);
                    if(first <= noteCount && count <= noteCount - first)
                        SDL_DrawGPUPrimitives(render_pass, 6, count, 0, first);
                }
            };

            drawRange(0, whiteNoteCount);
            drawRange(whiteNoteCount, noteCount);
        }
    }

    // Draw piano keyboard
    if(kbReady)
    {
        KbUniformsGpu ku{ (f32)width, (f32)height, 0, 0 };
        SDL_PushGPUVertexUniformData(cmd_buf, 0, &ku, sizeof(ku));
        SDL_BindGPUGraphicsPipeline(render_pass, kbPipeline);
        SDL_GPUBuffer* sb[1] = { kbStateBuffer };
        SDL_BindGPUVertexStorageBuffers(render_pass, 0, sb, 1);
        SDL_DrawGPUPrimitives(render_pass, KB_TOTAL_VERTS, 1, 0, 0);
    }

    ImGui_ImplSDLGPU3_RenderDrawData(draw_data, cmd_buf, render_pass);

    SDL_EndGPURenderPass(render_pass);
    SDL_SubmitGPUCommandBuffer(cmd_buf);
    swapchainTexture = nullptr;
}

SDL_GPUShader* SDL_GPURenderer::LoadShaderRaw(SDL_GPUDevice* dev, const void* code, size_t codeSize, SDL_GPUShaderStage stage, const char* entrypoint, u32 numSamplers, u32 numStorageBuffers, u32 numUniformBuffers)
{
    SDL_GPUShaderCreateInfo ci{};
    ci.code                = static_cast<const Uint8*>(code);
    ci.code_size           = codeSize;
    ci.entrypoint          = entrypoint; // custom name
    ci.stage               = stage;

    // ci.format must be the single format of the provided bytecode, not a bitmask.
    // These embedded shaders are SPIR-V.
    SDL_GPUShaderFormat supported = SDL_GetGPUShaderFormats(dev);
    if(supported & SDL_GPU_SHADERFORMAT_SPIRV)
        ci.format = SDL_GPU_SHADERFORMAT_SPIRV;
    else if(supported & SDL_GPU_SHADERFORMAT_DXIL)
        ci.format = SDL_GPU_SHADERFORMAT_DXIL;
    else if(supported & SDL_GPU_SHADERFORMAT_MSL)
        ci.format = SDL_GPU_SHADERFORMAT_MSL;
    else if(supported & SDL_GPU_SHADERFORMAT_METALLIB)
        ci.format = SDL_GPU_SHADERFORMAT_METALLIB;
    else
    {
        Log::error("No supported shader format for embedded shader");
        return nullptr;
    }

    ci.num_samplers        = numSamplers;
    ci.num_storage_buffers = numStorageBuffers;
    ci.num_uniform_buffers = numUniformBuffers;
    return SDL_CreateGPUShader(dev, &ci);
}

void SDL_GPURenderer::SetPendingNotes(std::vector<GpuNote>&& notes)
{
    Log::debug("GPU notes: SetPendingNotes count=%zu", notes.size());
    std::lock_guard<std::mutex> lock(pendingNotesMutex);
    pendingNotes    = std::move(notes);
    hasPendingNotes = true;
}

void SDL_GPURenderer::ConsumePendingNotes()
{
    std::vector<GpuNote> notes;
    {
        std::lock_guard<std::mutex> lock(pendingNotesMutex);
        
        if(!hasPendingNotes)
            return;

        notes = std::move(pendingNotes);
        pendingNotes.clear();
        hasPendingNotes = false;
    }

    // Upload on the render/GPU thread.
    PushNotes(std::move(notes));
}

void SDL_GPURenderer::PushNotes(std::vector<GpuNote>&& newNotes)
{
    if(noteBuffer)
    {
        // Do not release a buffer that a submitted frame may still be reading.
        SDL_WaitForGPUIdle(device);
        SDL_ReleaseGPUBuffer(device, noteBuffer);
        noteBuffer = nullptr;
    }

    this->notes = std::move(newNotes);

    noteCount = static_cast<u32>(notes.size());
    noteStarts.clear();
    whiteNoteCount = 0;
    maxNoteLength  = 0.0f;
    Log::debug("GPU notes: PushNotes count=%u", noteCount);
    if(noteCount == 0)
        return;

    auto isSharpKey = [](u32 k)
    {
        int n = static_cast<int>(k % 12);
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    };

    noteStarts.resize(noteCount);
    for(u32 i = 0; i < noteCount; ++i)
    {
        const auto& n = notes[i];
        noteStarts[i] = n.start;

        if(n.length > maxNoteLength)
            maxNoteLength = n.length;

        if(!isSharpKey(n.key))
            ++whiteNoteCount;
    }

    const u32 size = noteCount * static_cast<u32>(sizeof(GpuNote));

    SDL_GPUBufferCreateInfo bci{};
    bci.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    bci.size  = size;
    noteBuffer = SDL_CreateGPUBuffer(device, &bci);

    SDL_GPUTransferBufferCreateInfo tci{};
    tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    tci.size  = size;
    SDL_GPUTransferBuffer* tbuf = SDL_CreateGPUTransferBuffer(device, &tci);

    void* mapped = SDL_MapGPUTransferBuffer(device, tbuf, false);
    SDL_memcpy(mapped, notes.data(), size);
    SDL_UnmapGPUTransferBuffer(device, tbuf);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* copy     = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTransferBufferLocation src{};
    src.transfer_buffer = tbuf;
    src.offset          = 0;

    SDL_GPUBufferRegion dst{};
    dst.buffer = noteBuffer;
    dst.offset = 0;
    dst.size   = size;

    SDL_UploadToGPUBuffer(copy, &src, &dst, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);

    SDL_ReleaseGPUTransferBuffer(device, tbuf);
}

void SDL_GPURenderer::UpdateGridLines(u32 winW, u32 winH, f32 tscr)
{
    gridLines.clear();
    verticalLineCount = 0;

    // Same derivation as SDLRenderer::DeriveGridColors().
    auto scaledBg = [](int c, f32 mul) -> f32
    {
        int v = static_cast<int>(static_cast<f32>(c) * mul);
        v = std::min(255, std::max(0, v));
        return static_cast<f32>(v) / 255.0f;
    };

    const f32 alpha = live_conf.background_image ? (50.0f / 255.0f) : 1.0f; // 0x32AFAFAF vs opaque
    gridDark     = { scaledBg(live_conf.bg_R, 0.7f), scaledBg(live_conf.bg_G, 0.7f), scaledBg(live_conf.bg_B, 0.7f), alpha };
    gridVeryDark = { scaledBg(live_conf.bg_R, 1.3f), scaledBg(live_conf.bg_G, 1.3f), scaledBg(live_conf.bg_B, 1.3f), alpha };

    // Vertical lines between adjacent white keys.
    if(live_conf.draw_vertical_lines)
    {
        int keyX[128];
        int keyWidth[128];
        BuildKeyLayout(winW, keyX, keyWidth);

        auto isSharpKey = [](int k)
        {
            const int n = k % 12;
            return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
        };

        for(int i = 1; i <= 127; ++i)
        {
            if(!isSharpKey(i - 1) && !isSharpKey(i))
            {
                f32 x = static_cast<f32>(keyX[i - 1] + keyWidth[i - 1]);
                x = floorf(x + 0.5f);
                gridLines.push_back({ x - 1.0f, 0.0f, 0.0f, 0.0f });
            }
        }
        verticalLineCount = static_cast<u32>(gridLines.size());
    }

    // Horizontal measure lines, using the same tempo-walk as SDLRenderer::DrawHorizontalLines().
    if(live_conf.draw_measure_lines && MidiPlayer && MidiPlayer->is_playback_started && tscr > 0.0f)
    {
        const auto& te = Midi_ctx.TempoEvents;
        if(!te.empty())
        {
            const int  beatsPerMeasure = 4;
            const f32  kbTop           = static_cast<f32>(winH) - static_cast<f32>(winW) * 82.0f / 1000.0f;
            const f64  pps             = static_cast<f64>(winH) / static_cast<f64>(tscr);
            const f64  t_cur           = MidiPlayer->Tplay;
            const f64  t_end           = t_cur + static_cast<f64>(tscr);

            f64 beatAccum = 0.0;
            for(size_t s = 0; s < te.size(); ++s)
            {
                const f64 segStart = te[s].T;
                const f64 segEnd   = (s + 1 < te.size()) ? te[s + 1].T : t_end + 1e12;

                if(segEnd <= t_cur)
                {
                    beatAccum += (segEnd - segStart) / (te[s].usPerQuarter * 1e-6);
                    continue;
                }

                const f64 segStartClamped = std::max(segStart, t_cur);
                f64       spb             = te[s].usPerQuarter * 1e-6;
                if(spb <= 0.0)
                    spb = 0.5;

                const f64 relBeat         = beatAccum + (segStartClamped - segStart) / spb;
                f64       nextMeasureBeat = std::ceil(relBeat / beatsPerMeasure) * beatsPerMeasure;
                f64       t               = segStart + (nextMeasureBeat - beatAccum) * spb;

                while(t <= segEnd && t <= t_end)
                {
                    f32 y = kbTop - static_cast<f32>((t - t_cur) * pps);
                    y = floorf(y + 0.5f);
                    if(y >= 0.0f && y <= kbTop)
                        gridLines.push_back({ y - 1.0f, 0.0f, 0.0f, 0.0f });

                    nextMeasureBeat += beatsPerMeasure;
                    t = segStart + (nextMeasureBeat - beatAccum) * spb;
                }

                beatAccum += (segEnd - segStart) / spb;
            }
        }
    }

    if(gridLines.empty())
        return;

    const u32 size = static_cast<u32>(gridLines.size()) * static_cast<u32>(sizeof(GridLine));

    if(!gridLineBuffer || !gridLineTransfer || gridLineCapacityBytes < size)
    {
        if(gridLineBuffer || gridLineTransfer)
            SDL_WaitForGPUIdle(device);

        if(gridLineBuffer)
        {
            SDL_ReleaseGPUBuffer(device, gridLineBuffer);
            gridLineBuffer = nullptr;
        }
        if(gridLineTransfer)
        {
            SDL_ReleaseGPUTransferBuffer(device, gridLineTransfer);
            gridLineTransfer = nullptr;
        }

        SDL_GPUBufferCreateInfo bci{};
        bci.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        bci.size  = size;
        gridLineBuffer = SDL_CreateGPUBuffer(device, &bci);

        SDL_GPUTransferBufferCreateInfo tci{};
        tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        tci.size  = size;
        gridLineTransfer = SDL_CreateGPUTransferBuffer(device, &tci);

        gridLineCapacityBytes = size;
    }

    void* mapped = SDL_MapGPUTransferBuffer(device, gridLineTransfer, true);
    SDL_memcpy(mapped, gridLines.data(), size);
    SDL_UnmapGPUTransferBuffer(device, gridLineTransfer);

    SDL_GPUCommandBuffer* cmd  = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass*      copy = SDL_BeginGPUCopyPass(cmd);

    SDL_GPUTransferBufferLocation src{ gridLineTransfer, 0 };
    SDL_GPUBufferRegion           dst{ gridLineBuffer, 0, size };
    SDL_UploadToGPUBuffer(copy, &src, &dst, true);

    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
}