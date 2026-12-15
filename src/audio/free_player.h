#ifndef FREE_PLAYER_H
#define FREE_PLAYER_H

#include <vector>

#include <kasaria.h>

#include "../render/ui.h"




class FreeMIDIPlayer
{
    public:
        typedef struct
        {
            u8 midi_key;
            u16 sdl_key;
        }KeyMap;

        std::vector<KeyMap> default_keymap;
        
        Kasaria *free_player_synth = nullptr;
        FreeMIDIPlayer();
        ~FreeMIDIPlayer();

        void LoadSoundfonts(std::vector<UI::SoundfontItem> enabled_soundfonts);
        void PlayAllNoteOff();
        void SwitchBank(u16 bank);
        void SwitchChannel(u8 ch);
        void HandleNoteOnKeys(u16 keys);
        void HandleNoteOffKeys(u16 keys);
        void ResetNotes();

    private:
        i8 current_midi_channel;
};
#endif