#pragma once

#include <cstddef>
#include <cstdint>

namespace dxvk {

  enum class D3D9TraceOp : size_t {
    SetRenderState,
    SetTexture,
    SetSamplerState,
    SetTextureStageState,
    SetViewport,
    SetRenderTarget,
    SetDepthStencilSurface,
    SetVertexShader,
    SetPixelShader,
    SetVertexDeclaration,
    SetStreamSource,
    SetIndices,
    DrawPrimitive,
    DrawIndexedPrimitive,
    DrawPrimitiveUP,
    DrawIndexedPrimitiveUP,
    CreateTexture,
    CreateCubeTexture,
    CreateVolumeTexture,
    CreateVertexBuffer,
    CreateIndexBuffer,
    CreateVertexShader,
    CreatePixelShader,
    CreateRenderTarget,
    CreateDepthStencilSurface,
    Present,
    Reset,
    Count,
  };

  // The runtime enables this only for an explicit diagnostic launch. The hot
  // path is one atomic branch and increment; file I/O is done at frame cadence.
  void d3d9TraceConfigure(const char* path, bool enabled);
  void d3d9TraceCount(D3D9TraceOp op);
  void d3d9TraceEvent(const char* name, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
  void d3d9TraceShader(const char* stage, uint32_t version, const void* bytecode, size_t size);
  void d3d9TraceFrame();
  void d3d9TraceFinish();

}

#if defined(__cplusplus)
extern "C" {
#endif

void dxvk_d3d9_trace_configure(const char* path, int enabled);
void dxvk_d3d9_trace_finish(void);

#if defined(__cplusplus)
}
#endif
