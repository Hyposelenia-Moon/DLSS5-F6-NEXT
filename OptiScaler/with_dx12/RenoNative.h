// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "F6HdrAddon.h"
#include <atomic>
#include <memory>
#include <d3d11_1.h>
#include <wrl/client.h>

namespace f6hdr::native
{
bool IsTarget();
bool Publish(ID3D11Device* device, bool nativePq, bool nr, bool nextFrame = true);
void Detach(ID3D11Device* device);
void Remember(ID3D11DeviceChild* shader, const void* data, SIZE_T size, bool compute);

enum class Stage { Raster, Compute };
struct Pipeline;
// All consumers see the original game bindings. Only the physical operation
// between this constructor and destructor sees the matching shader and b13.
class Scope final
{
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    ID3D11DeviceContext* context = nullptr;
    std::shared_ptr<Pipeline> pipeline;
    Ptr<ID3D11PixelShader> ps;
    Ptr<ID3D11ComputeShader> cs;
    Ptr<ID3D11Buffer> oldBuffer;
    Ptr<ID3D11DeviceContext1> ranged;
    UINT first = 0, count = 0;
    unsigned hit = 0;
    void Begin(ID3D11DeviceContext*, Stage, bool);
    void Restore();

public:
    inline static std::atomic<ID3D11DeviceContext*> active {};
    Scope(ID3D11DeviceContext* c, Stage stage, bool eligible, bool lutDispatch = false)
    {
        if (eligible && c && active.load(std::memory_order_acquire) == c && !AddonConflict())
            Begin(c, stage, lutDispatch);
    }
    ~Scope() { if (context) Restore(); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};
}
