#include <sstream>
#include <backend_render/imgui_impl_sdl3.h>





#include "visualizer_handler.h"
#include "render/SDLRenderer/note_buffer.h"
#include "render/SDLRenderer/SDLRenderer.h"
#include "render/ui.h"
#include "globals.h"
#include "logger.h"






#ifndef PLATFORM_ANDROID
void ToggleFullscreen(SDL_Window *window)
{
    if(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)
        SDL_SetWindowFullscreen(window, false);
    else
    {
        SDL_SetWindowFullscreenMode(window, NULL); // use current display mode
        SDL_SetWindowFullscreen(window, true);
    }
}
#endif







void      VisualizerHandler::setType(Type type)
{
    vis_type_num = type;
}

VisualizerHandler::Type VisualizerHandler::getType() const
{
    Type vis_type;

    // Todo

    return vis_type;
}

VisualizerHandler::VisualizerHandler()
{
    // Handle initialization of the GPU based visualizer first (Soon)
    // If not working fallback to the legacy visualizer
    // Then handle the mainloop, logic and GUI display

    keep_running = true;


    SDL_Init(SDL_INIT_VIDEO);

    
    video_driver = SDL_GetCurrentVideoDriver();


#ifdef PLATFORM_ANDROID
    main_win = SDL_CreateWindow("NVi-PFA", 1920, 1080, 0);
#else
    main_win = SDL_CreateWindow("NVi-PFA", 1912, 1000, SDL_WINDOW_RESIZABLE | SDL_WINDOW_MAXIMIZED);
    SDL_SetWindowMinimumSize(main_win, 745, 716);
#endif


// Don't set window position on Wayland as it can throw errors on exit
#ifndef PLATFORM_ANDROID
    if(strcmp(video_driver, "wayland") != 0)
        SDL_SetWindowPosition(main_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
#else
    SDL_SetWindowPosition(main_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
#endif

     SDL_ShowWindow(main_win);



    // Create graphics rendering

    // Try to initialize the SDL_gpu visualizer first
    GPU_Renderer = new SDL_GPURenderer(main_win);

    if(!GPU_Renderer->IsInit()) // if it fails
    {
        // Fall back to SDL_renderer visualizer (bruh)
        DefaultRenderer = new SDLRenderer(main_win);
        gui = new UI(Legacy);
        RenderPFN = &VisualizerHandler::ImplSDL_RenderVisLoop;
    }
    else
    {
        gui = new UI(GPU);
        RenderPFN = &VisualizerHandler::ImplSDL_GPU_RenderVisLoop;

        GPU_Renderer->LoadBgImage(live_conf.background_image_path);
        GPU_Renderer->draw_bg_img = live_conf.background_image;
    }
}

void VisualizerHandler::ImplSDL_RenderVisLoop()
{
    // Check if playback just ended (and we need to handle that)
    if(!MidiPlayer->playback_ended && MidiPlayer->IsMIDIEnded())
    {
        MidiPlayer->playback_ended = true;
        MidiPlayer->Tplay          = 1.0;  // Add a bit more to fully finish the note visualization
        MidiPlayer->is_paused      = true; // Just mark as paused when it ends

        // Save the position at the end
        MidiPlayer->UpdateEndPosition();

        if(loaded_config.audio_drv_name == "disk")
            au_stm->Close();
    }


    frameRate = gui->fps;

    // Set note size / note speed
    _WinH     = DefaultRenderer->WinH - DefaultRenderer->WinW * 80 / 1000;
    Tscr      = (double)_WinH / gui->live_note_speed;

    
    f64 tick_target = 1.0;
    
    if(smooth_tick_scale <= 0.0)
        smooth_tick_scale = tick_target;
    else
        smooth_tick_scale += (tick_target - smooth_tick_scale) * 0.12;
    f64 eff_scale = (smooth_tick_scale > 0.001) ? smooth_tick_scale : 1.0;
    vis_Tscr = Tscr / eff_scale;


    // Repeatedly call this function to start midi playback until the midi loader thread is finished
    //MidiPlayer->UpdateState();



    // Start visualizing only if the synth's midi player is ready
    if(MidiPlayer->IsActive())
    {
        //Log::debug("updating midi vis");
        
        MidiPlayer->is_playback_started = true;
        Midi_ctx.update_to(MidiPlayer->Tplay + Tscr);
        Midi_ctx.remove_to(MidiPlayer->Tplay);
    }
    else
        MidiPlayer->is_playback_started = false;


    DefaultRenderer->clear();

    while(SDL_PollEvent(&Evt))
    {
        frameStart = SDL_GetTicks(); // Get the current time in milliseconds
        ImGui_ImplSDL3_ProcessEvent(&Evt);
        if(Evt.type == SDL_EVENT_QUIT)
            vis->keep_running = false;

        if(Evt.type == SDL_EVENT_WINDOW_RESIZED)
            DefaultRenderer->HandleResize(Evt.window.data1, Evt.window.data2);

        if(Evt.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            vis->keep_running = false;

#ifndef PLATFORM_ANDROID
        // Allow keyboard input only if the main window is not on display
        // This avoids playback control interferance when typing into the search boxes
        if(!gui->main_gui_window)
        {
            if(Evt.type == SDL_EVENT_KEY_DOWN)
            {
                SDL_Keymod mods = SDL_GetModState();
                switch(Evt.key.key)
                {
                case SDLK_SPACE:
                    MidiPlayer->Pause();
                    break;
                case SDLK_LEFT:
                    MidiPlayer->Seek_lazy(-MidiPlayer->seek_amount);
                    break;
                case SDLK_RIGHT:
                    MidiPlayer->Seek_lazy(MidiPlayer->seek_amount);
                    break;
                case SDLK_D: // Only for development purposes
                    gui->show_demo_window = true;
                    break;
                case SDLK_RETURN:
                    if(mods & SDL_KMOD_RALT)
                    {
                        ToggleFullscreen(DefaultRenderer->Win);
                    }
                    break;
                break;
                case SDLK_Q:
                    vis->keep_running = false;
                    break;
                }
            }
        }
#endif
    }

    // Set the background color again but with live color changes
    SDL_SetRenderDrawColor(DefaultRenderer->Ren, gui->liveColor.r, gui->liveColor.g, gui->liveColor.b, gui->liveColor.a);

    // Check whether the background image is enabled
    if(live_conf.background_image)
        SDL_RenderTexture(DefaultRenderer->Ren, DefaultRenderer->background_img, NULL, NULL);

    // and on top of the background image draw the vertical lines
    if(live_conf.draw_vertical_lines)
        DefaultRenderer->DrawBackgroundGrid();

    if(live_conf.draw_measure_lines)
        DefaultRenderer->DrawHorizontalLines();


    note_buf.clear();


    // Always draw notes

    if(MidiPlayer->is_playback_started) // This simple check makes the FPS to NOT drop after very high NPS
        for(int i = 0; i != 128; ++i)
        {
            for(const NVnote &n : Midi_ctx.Note_list[SDLRenderer::KeyMap[i]])
                // RenderWin->DrawNote(i, n, UI::live_note_speed); // Direct drawing
                note_buf.emplace_back(NoteBuffer::Note { NVMidi::u16_t(i), n, gui->live_note_speed }); // Layered drawing
            NoteBuffer::DrawNotes(live_conf);  // Available only if no direct note drawing is set
        }



    DefaultRenderer->DrawKeyBoard();  // Render the piano keyboard
    gui->Render();

    // Outdated FPS adjustment
    // This also caused noticeable FPS drops on mouse movement across the screen in combination with imgui elements
    /*
    frameTime = SDL_GetTicks() - frameStart;
    if(frameDelay > frameTime)
        SDL_Delay(frameDelay - frameTime);  // Delay to maintain consistent frame rate
    */

    // FPS Adjustment
    u64 frame_start = SDL_GetTicksNS();
    u64 elapsed     = SDL_GetTicksNS() - frame_start;
    u64 target      = 1000000000ULL / frameRate;

    if(elapsed < target)
        SDL_DelayNS(target - elapsed);

    // Display the rendered frames
    SDL_RenderPresent(DefaultRenderer->Ren);

    // Only update Tplay if actively playing and not at the end
    if(!MidiPlayer->is_paused && !MidiPlayer->playback_ended && MidiPlayer->IsActive())
        MidiPlayer->UpdateMidiPos();
}

void VisualizerHandler::ImplSDL_GPU_RenderVisLoop()
{
    if(!MidiPlayer->playback_ended && MidiPlayer->IsMIDIEnded())
    {
        MidiPlayer->playback_ended = true;
        MidiPlayer->Tplay          = 1.0;  // Add a bit more to fully finish the note visualization
        MidiPlayer->is_paused      = true; // Just mark as paused when it ends

        // Save the position at the end
        MidiPlayer->UpdateEndPosition();

        if(loaded_config.audio_drv_name == "disk")
            au_stm->Close();
    }

    // Repeatedly call this function to start midi playback until the midi loader thread is finished
    //MidiPlayer->UpdateState(); // No longer needed

    frameRate = gui->fps;

    // Same note-space setup as the SDLRenderer loop. The GPU loop needs this
    // too so the grid can see tempo events and use the same visible window.
    int winW = 0;
    int winH = 0;
    SDL_GetWindowSize(main_win, &winW, &winH);

    _WinH = winH - winW * 80 / 1000;
    Tscr  = static_cast<f64>(_WinH) / gui->live_note_speed;

    f64 tick_target = 1.0;
    if(smooth_tick_scale <= 0.0)
        smooth_tick_scale = tick_target;
    else
        smooth_tick_scale += (tick_target - smooth_tick_scale) * 0.12;

    f64 eff_scale = (smooth_tick_scale > 0.001) ? smooth_tick_scale : 1.0;
    vis_Tscr = Tscr / eff_scale;

    
    if(MidiPlayer->IsActive())
    {
        MidiPlayer->is_playback_started = true;
        //Midi_ctx.update_to(MidiPlayer->Tplay + Tscr);
        //Midi_ctx.remove_to(MidiPlayer->Tplay);
    }
    else
        MidiPlayer->is_playback_started = false;

    while(SDL_PollEvent(&Evt))
    {
        frameStart = SDL_GetTicks(); // Get the current time in milliseconds
        ImGui_ImplSDL3_ProcessEvent(&Evt);
        if(Evt.type == SDL_EVENT_QUIT)
            vis->keep_running = false;


#ifndef PLATFORM_ANDROID
        if(Evt.type == SDL_EVENT_KEY_DOWN)
        {
            if(!Evt.key.repeat && !gui->IsTextInputFocused() && live_conf.free_player_feature)
                free_player->HandleNoteOnKeys(Evt.key.key);
            
            SDL_Keymod mods = SDL_GetModState();
            switch(Evt.key.key)
            {
                case SDLK_SPACE:
                    MidiPlayer->Pause();
                    break;
                case SDLK_LEFT:
                    MidiPlayer->Seek_lazy(-MidiPlayer->seek_amount);
                    break;
                case SDLK_RIGHT:
                    MidiPlayer->Seek_lazy(MidiPlayer->seek_amount);
                    break;
                case SDLK_D: // Only for development purposes
                    if(mods & SDL_KMOD_CTRL)
                        gui->show_demo_window = true;
                    break;
                case SDLK_RETURN:
                    if(mods & SDL_KMOD_RALT)
                    {
                        bool is_fullscreen = (SDL_GetWindowFlags(main_win) & SDL_WINDOW_FULLSCREEN) != 0;
                        SDL_SetWindowFullscreen(main_win, is_fullscreen ? 0 : SDL_WINDOW_FULLSCREEN);
                    }
                    break;
                break;
                case SDLK_P:
                    if(mods & SDL_KMOD_RALT)
                    {
                        live_conf.free_player_feature = true;
                        gui->show_free_player_section = live_conf.free_player_feature;
                        Config::Save(live_conf);
                    }
                    break;
                break;
                case SDLK_L:
                    if(mods & SDL_KMOD_RALT)
                    {
                        free_player->PlayAllNoteOff();
                        live_conf.free_player_feature = false;
                        gui->show_free_player_section = live_conf.free_player_feature;
                        Config::Save(live_conf);
                    }
                    break;
                break;
                case SDLK_R:
                    if(mods & SDL_KMOD_LALT && live_conf.free_player_feature)
                    {
                        free_player->ResetNotes();
                    }
                    break;
                break;
                // case SDLK_Q:
                //     vis->keep_running = false;
                //     break;
            }
        }
        if(Evt.type == SDL_EVENT_KEY_UP && !gui->IsTextInputFocused() && live_conf.free_player_feature)
        {
            free_player->HandleNoteOffKeys(Evt.key.key);
        }

        if(Evt.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            vis->keep_running = false;
#endif
    }

    gui->Render();

    GPU_Renderer->Render();
    GPU_Renderer->ConsumePendingNotes();

    // Only update Tplay if actively playing and not at the end
    if(!MidiPlayer->is_paused && !MidiPlayer->playback_ended && MidiPlayer->IsActive())
        MidiPlayer->UpdateMidiPos();
}

bool VisualizerHandler::isDesktopSession()
{
    if(!video_driver)
        return false;
    return strcmp(video_driver, "wayland") == 0 || strcmp(video_driver, "x11") == 0;
}

VisualizerHandler::~VisualizerHandler()
{
    // Check first what visualizer is being used and clean up accordingly (Todo soon)
    keep_running = false;

    int exit_code = 0;
    //MidiPlayer->Close();
    Midi_ctx.destroy_all();

    const char *sdl_err = SDL_GetError();
    if(sdl_err && *sdl_err)
    {
        std::ostringstream temp;
        temp << "Caught last Error: " << sdl_err;

        if(isDesktopSession())
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Last SDL Error: ", temp.str().c_str(), nullptr);

        Log::error("", "SDL_GetError(): %s", sdl_err);
        exit_code = 1;
    }
    delete au_stm;
    delete MidiPlayer;
    delete free_player;
    delete gui;

    if(GPU_Renderer->IsInit())
        delete GPU_Renderer;
    else
        delete DefaultRenderer;

    SDL_DestroyWindow(main_win);
    SDL_Quit();

    // No dangling pointer class
    MidiPlayer       = nullptr;
    free_player      = nullptr;
    au_stm           = nullptr;
    DefaultRenderer  = nullptr;
    GPU_Renderer     = nullptr;
    gui              = nullptr;
    
    Log::closeFile();
    //exit(exit_code);
}