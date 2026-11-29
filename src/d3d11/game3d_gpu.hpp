#pragma once
// GPU renderer of the Game3D scene (fg_testwindow's test game): the courtyard of game3d.cpp ray cast per pixel in a
// compute shader, so the test game runs at game resolutions and frame rates and loads the GPU with real rendering.
// The scene data (primitives, walkers, sun) comes from Game3D; the shading is an HLSL port of Game3D::shade() and
// SyntheticScene's game HUD: change them together (unit test "game3d: GPU renderer matches the CPU reference").

#include <d3d11.h>
#include <wrl/client.h>

#include <cstdint>
#include <string>

#include "game3d.hpp"

namespace gfg {

class Game3DGpu {
public:
    struct View {
        double seconds = 0.0;  // scene time (Game3D seconds)
        Game3D::Camera cam;
        int aa = 1;               // n x n samples per pixel
        bool classicHud = true;   // crosshair, HUD box and subtitle strokes of SyntheticScene's game3d
        int flash = 0;            // 1: white frame, 2: white 64x64 patch in the centre (fg_latency)
        uint32_t frame = 0;       // frame counter (per-frame noise)
        float damage = 0.0f;      // red damage vignette at the screen edges (0-1)
        bool effects = false;     // burning barrel, smoke, sparks, explosions, puddles, reflections (test game)
        float muzzle = 0.0f;      // muzzle flash (0-1, with effects)
        bool night = false;       // moonlit night, stars, street lamps, lit windows
        bool flashlight = false;  // night: a flashlight cone along lightDir from the camera's side
        Vec3 lightDir{0.0f, 0.0f, 1.0f};
        // Post-processing like games: camera motion blur (share of the frame interval the shutter is open,
        // towards prevCam, the previous frame's camera), film grain, vignette, chromatic aberration.
        float motionBlur = 0.0f;
        Game3D::Camera prevCam;
        bool grain = false, vignette = false, chromatic = false;
        // UI layer composited over the scene: premultiplied RGBA8, same size as the target (nullptr = none).
        ID3D11ShaderResourceView* overlay = nullptr;
    };

    bool init(ID3D11Device* device, const Game3D& scene, std::string* error);
    // Renders into `target`: UAV of an RGBA8 UNORM texture of width x height.
    void render(ID3D11DeviceContext* ctx, ID3D11UnorderedAccessView* target, int width, int height, const View& v);

private:
    template <class T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;
    const Game3D* scene_ = nullptr;
    ComPtr<ID3D11ComputeShader> cs_, postCs_;
    ID3D11Device* device_ = nullptr;
    ComPtr<ID3D11Texture2D> sceneTex_;  // first pass's image when post-processing
    ComPtr<ID3D11UnorderedAccessView> sceneUav_;
    ComPtr<ID3D11ShaderResourceView> sceneSrv_;
    ComPtr<ID3D11Buffer> prims_, cb_;
    ComPtr<ID3D11ShaderResourceView> primsSrv_;
    uint32_t primCount_ = 0;
};

}  // namespace gfg
