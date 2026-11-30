#ifndef SDL_GPU_RENDERER_H
#define SDL_GPU_RENDERER_H

#include <vector>
#include <mutex>
#include <string>

#include <SDL3/SDL.h>

#include "../../mb_types.h"
#include "note_structs.h"







class SDL_GPURenderer
{
    public:
        bool draw_bg_img;
        struct KbKeyStateGpu { u32 pressed; u32 color; u32 pad0; u32 pad1; };
        struct KbUniformsGpu { f32 winW, winH, pad0, pad1; };

        static constexpr u32 KB_TOTAL_PRIMS = 3 + 75*5 + 53*6; // 696
        static constexpr u32 KB_TOTAL_VERTS = KB_TOTAL_PRIMS * 6;
        
        static SDL_GPUDevice* device;
        static SDL_GPUTexture* swapchainTexture;
        
        SDL_GPURenderer(SDL_Window *window);
        ~SDL_GPURenderer();

        bool IsInit() { return is_init; };

        SDL_GPUDevice       *Device() const { return device; }
        SDL_GPUTextureFormat TargetFormat() const { return target_format; }
        SDL_GPUPresentMode   PresentMode() const { return present_mode; }

        SDL_GPUShader* LoadShaderRaw(SDL_GPUDevice* dev, const void* code, size_t codeSize, SDL_GPUShaderStage stage, const char* entrypoint, u32 numSamplers = 0, u32 numStorageBuffers = 0, u32 numUniformBuffers = 0);

        void RequestVSync(bool enabled);
        void ApplyPendingPresentMode();

        void LoadBgImage(std::string img_path);

        void SetPendingNotes(std::vector<GpuNote>&& notes); // load thread
        void ConsumePendingNotes();
        void PushNotes(std::vector<GpuNote>&& notes);
        void EnsureKeyGeom(u32 winW, u32 winH);
        void Render();



    private:
        bool is_init = false;

        // Background grid
        SDL_GPUGraphicsPipeline *gridPipeline       = nullptr;
        SDL_GPUBuffer           *gridLineBuffer     = nullptr;
        SDL_GPUTransferBuffer   *gridLineTransfer   = nullptr;
        u32                      gridLineCapacityBytes = 0;
        u32                      verticalLineCount   = 0;
        std::vector<GridLine>    gridLines;
        GpuColor                 gridDark;
        GpuColor                 gridVeryDark;
        
        // Background image
        SDL_GPUSampler          *bg_img_sampler       = nullptr;
        SDL_GPUTexture          *bg_img_texture       = nullptr;
        SDL_GPUGraphicsPipeline *bg_img_pipeline      = nullptr;
        SDL_Window              *current_window;
        SDL_GPUTextureFormat     target_format        = SDL_GPU_TEXTUREFORMAT_INVALID;
        SDL_GPUPresentMode       present_mode         = SDL_GPU_PRESENTMODE_VSYNC;
        SDL_GPUPresentMode       pending_present_mode = SDL_GPU_PRESENTMODE_VSYNC;

        size_t sweepLo   = 0;
        f32    lastTplay = -1.0f;

        // Notes
        SDL_GPUGraphicsPipeline *notePipeline;
        SDL_GPUBuffer*           noteBuffer           = nullptr;
        SDL_GPUTransferBuffer*   noteTransfer         = nullptr;
        u32                      noteCount            = 0;
        u32                      noteCapacityBytes    = 0;
        std::mutex               pendingNotesMutex;
        std::vector<GpuNote>     pendingNotes;
        bool                     hasPendingNotes           = false;
        u32                      noteTransferCapacityBytes = 0;
        f32                      maxNoteLength             = 0.0f;
        f32                      longNoteThresh           = 10.0f;
        std::vector<u32>         longNoteIdx;
        u32                      whiteNoteCount = 0;
        std::vector<f32>         noteStarts;
        std::vector<GpuNote>     notes;               // CPU copy for visible-range upload

        // Piano keyboard
        SDL_GPUBuffer*           keyGeomBuffer        = nullptr;
        u32                      keyGeomCapacityBytes = 0;
        std::vector<GpuNote>     visibleScratch;
        std::vector<u32>         visibleIdxScratch;
        std::vector<u32>         startSortedIdx;
        SDL_GPUGraphicsPipeline *kbPipeline      = nullptr;
        SDL_GPUBuffer           *kbStateBuffer   = nullptr;
        SDL_GPUTransferBuffer   *kbStateTransfer = nullptr;
        bool KeyPress[128];
        u32  KeyColor[128];    
  
        void BuildKeyLayout(u32 winW, int keyX[128], int keyWidth[128]);
        void UpdateGridLines(u32 winW, u32 winH, f32 tscr);
};
#endif