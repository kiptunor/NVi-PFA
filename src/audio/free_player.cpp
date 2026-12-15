
#include <SDL3/SDL.h>

#include "free_player.h"

#include "../globals.h"
#include "../logger.h"


FreeMIDIPlayer::FreeMIDIPlayer()
{
    current_midi_channel = 1;
    free_player_synth = ksr_init(0);

    KasariaConfig synth_cfg;

    // clang-format off
    synth_cfg =
    {
        .amplification           = 100,
        .voice_limit             = loaded_config.voice_count,
        .sample_rate             = 48000,
        .control_rate            = 100,
        .default_program         = 0,
        .low_note_velocity       = loaded_config.vel_min,
        .high_note_velocity      = loaded_config.vel_max,
        .audio_frame_size        = live_conf.audio_frame_size,
        .midi_chunk_size         = live_conf.midi_chunk_size,
        .reverb_preset           = live_conf.reverb_preset_idx,
        .immediate_panning       = false,
        .mono_audio              = false,
        .fast_decay              = true,
        .antialiasing            = true,
        .pre_resample            = true,
        .velocity_skipping       = loaded_config.vel_filter,
        .skip_initial_silence    = false,
        .allow_overlapping_notes = live_conf.overlapping_notes,
        .midi_chunk_limiter      = live_conf.midi_chunk_limiter,
        .audio_compressor        = true
    };
    // clang-format on

    ksr_set_config(free_player_synth, synth_cfg);

    default_keymap =
    {
        { 48, SDLK_Z            },
        { 49, SDLK_X            },
        { 50, SDLK_C            },
        { 51, SDLK_V            },
        { 52, SDLK_B            },
        { 53, SDLK_N            },
        { 54, SDLK_M            },
        { 55, SDLK_COMMA        },
        { 56, SDLK_PERIOD       },
        { 57, SDLK_SLASH        },
        { 58, SDLK_A            },
        { 59, SDLK_S            },
        { 60, SDLK_D            },
        { 61, SDLK_F            },
        { 62, SDLK_G            },
        { 63, SDLK_H            },
        { 64, SDLK_J            },
        { 65, SDLK_K            },
        { 66, SDLK_L            },
        { 67, SDLK_SEMICOLON    },
        { 68, SDLK_APOSTROPHE   },
        { 69, SDLK_Q            },
        { 70, SDLK_W            },
        { 71, SDLK_E            },
        { 72, SDLK_R            },
        { 73, SDLK_T            },
        { 74, SDLK_Y            },
        { 75, SDLK_U            },
        { 76, SDLK_I            },
        { 77, SDLK_O            },
        { 78, SDLK_P            },
        { 79, SDLK_LEFTBRACKET  },
        { 80, SDLK_RIGHTBRACKET },
        { 81, SDLK_BACKSLASH    },
        { 82, SDLK_1            },
        { 83, SDLK_2            },
        { 84, SDLK_3            },
        { 85, SDLK_4            },
        { 86, SDLK_5            },
        { 87, SDLK_6            },
        { 88, SDLK_7            },
        { 89, SDLK_8            },
        { 90, SDLK_9            },
        { 91, SDLK_0            },
        { 92, SDLK_MINUS        },
        { 93, SDLK_EQUALS       }
    };
}

FreeMIDIPlayer::~FreeMIDIPlayer()
{
    ksr_shutdown(free_player_synth);
}

void FreeMIDIPlayer::LoadSoundfonts(std::vector<UI::SoundfontItem> enabled_soundfonts)
{
    std::vector<KsrSoundfontOpts> sf_opts;

    for(size_t i = 0; i < enabled_soundfonts.size(); ++i) // Iterate through all enabled soundfonts
    {
        const auto &soundfont_item = enabled_soundfonts[i];
        if(enabled_soundfonts[i].checked)
        {
            // Set soundfont options (active_presets, bank, preset, load_percussion_bank)

            // sf_opts.emplace_back(KsrSoundfontOpts{5, 0, 0, 1});
            sf_opts.emplace_back(KsrSoundfontOpts { 128, 0, 0, 1 });

            ksr_load_soundfont_file(free_player_synth, enabled_soundfonts[i].label.c_str(), sf_opts.back());
        }
    }
}

void FreeMIDIPlayer::HandleNoteOnKeys(u16 keys)
{
    if(current_midi_channel < 0 || current_midi_channel > 15)
    {
        Log::error("Invalid midi channel for note on: %d", current_midi_channel);
        return;
    }
    
    for(size_t i = 0; i < default_keymap.size(); ++i)
    {
        if(default_keymap[i].sdl_key == keys)
            ksr_channel_note_on(free_player_synth, current_midi_channel, default_keymap[i].midi_key, 127);
    }
}

void FreeMIDIPlayer::HandleNoteOffKeys(u16 keys)
{
    if(current_midi_channel < 0 || current_midi_channel > 15)
    {
        Log::error("Invalid midi channel for note off: %d", current_midi_channel);
        return;
    }
    
    for(size_t i = 0; i < default_keymap.size(); ++i)
    {
        if(default_keymap[i].sdl_key == keys)
            ksr_channel_note_off(free_player_synth, current_midi_channel, default_keymap[i].midi_key);
    }
}

void FreeMIDIPlayer::PlayAllNoteOff()
{
    ksr_channel_note_off(free_player_synth, current_midi_channel, 66);
}

void FreeMIDIPlayer::SwitchBank(u16 bank)
{
    ksr_channel_set_program(free_player_synth, current_midi_channel, bank);
}

void FreeMIDIPlayer::SwitchChannel(u8 ch)
{
    current_midi_channel = ch;
}

void FreeMIDIPlayer::ResetNotes()
{
    ksr_reset(free_player_synth);
}