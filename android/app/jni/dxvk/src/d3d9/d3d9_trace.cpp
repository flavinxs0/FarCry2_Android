#include "d3d9_trace.h"

#include <array>
#include <atomic>
#include <cstdio>
#include <mutex>

namespace dxvk {
namespace {

  constexpr size_t kOpCount = static_cast<size_t>(D3D9TraceOp::Count);
  constexpr uint64_t kFramesPerSnapshot = 60;
  constexpr uint64_t kMaxEvents = 4096;

  constexpr std::array<const char*, kOpCount> kOpNames = {
    "SetRenderState", "SetTexture", "SetSamplerState", "SetTextureStageState",
    "SetViewport", "SetRenderTarget", "SetDepthStencilSurface", "SetVertexShader",
    "SetPixelShader", "SetVertexDeclaration", "SetStreamSource", "SetIndices",
    "DrawPrimitive", "DrawIndexedPrimitive", "DrawPrimitiveUP", "DrawIndexedPrimitiveUP",
    "CreateTexture", "CreateCubeTexture", "CreateVolumeTexture", "CreateVertexBuffer",
    "CreateIndexBuffer", "CreateVertexShader", "CreatePixelShader", "CreateRenderTarget",
    "CreateDepthStencilSurface", "Present", "Reset",
  };

  std::array<std::atomic<uint64_t>, kOpCount> g_counts{};
  std::atomic<bool> g_enabled{false};
  std::atomic<uint64_t> g_frame{0};
  std::atomic<uint64_t> g_eventCount{0};
  std::mutex g_fileMutex;
  FILE* g_file = nullptr;

  void writeSnapshotLocked(uint64_t frame, const char* tag) {
    if (!g_file)
      return;

    std::fprintf(g_file, "%s,%llu", tag, static_cast<unsigned long long>(frame));
    for (size_t i = 0; i < kOpCount; ++i) {
      uint64_t value = g_counts[i].exchange(0, std::memory_order_relaxed);
      if (value)
        std::fprintf(g_file, ",%s=%llu", kOpNames[i], static_cast<unsigned long long>(value));
    }
    std::fputc('\n', g_file);
    std::fflush(g_file);
  }

  void writeEventPrefixLocked(const char* kind) {
    if (g_file)
      std::fprintf(g_file, "%s", kind);
  }

}

void d3d9TraceConfigure(const char* path, bool enabled) {
  g_enabled.store(false, std::memory_order_release);
  std::lock_guard<std::mutex> lock(g_fileMutex);
  if (g_file) {
    std::fclose(g_file);
    g_file = nullptr;
  }

  g_frame.store(0, std::memory_order_relaxed);
  g_eventCount.store(0, std::memory_order_relaxed);
  for (auto& count : g_counts)
    count.store(0, std::memory_order_relaxed);

  if (!enabled || !path || !*path)
    return;

  g_file = std::fopen(path, "w");
  if (!g_file)
    return;

  std::fprintf(g_file, "FC2_D3D9_TRACE,1\nSCOPE,aggregated API counters and shader metadata; shader bytecode is not stored\n");
  std::fflush(g_file);
  g_enabled.store(true, std::memory_order_release);
}

void d3d9TraceCount(D3D9TraceOp op) {
  if (!g_enabled.load(std::memory_order_relaxed))
    return;
  size_t index = static_cast<size_t>(op);
  if (index < kOpCount)
    g_counts[index].fetch_add(1, std::memory_order_relaxed);
}

void d3d9TraceEvent(const char* name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
  if (!g_enabled.load(std::memory_order_relaxed) || !name)
    return;
  if (g_eventCount.fetch_add(1, std::memory_order_relaxed) >= kMaxEvents)
    return;

  std::lock_guard<std::mutex> lock(g_fileMutex);
  if (!g_file)
    return;
  writeEventPrefixLocked("EVENT");
  std::fprintf(g_file, ",%s,0x%llX,0x%llX,0x%llX,0x%llX\n", name,
    static_cast<unsigned long long>(a), static_cast<unsigned long long>(b),
    static_cast<unsigned long long>(c), static_cast<unsigned long long>(d));
  std::fflush(g_file);
}

void d3d9TraceShader(const char* stage, uint32_t version, const void* bytecode, size_t size) {
  if (!g_enabled.load(std::memory_order_relaxed) || !stage || !bytecode || !size)
    return;
  if (g_eventCount.fetch_add(1, std::memory_order_relaxed) >= kMaxEvents)
    return;

  const auto* bytes = static_cast<const uint8_t*>(bytecode);
  uint64_t hash = 14695981039346656037ull;
  for (size_t i = 0; i < size; ++i) {
    hash ^= bytes[i];
    hash *= 1099511628211ull;
  }

  std::lock_guard<std::mutex> lock(g_fileMutex);
  if (!g_file)
    return;
  writeEventPrefixLocked("SHADER");
  std::fprintf(g_file, ",%s,version=0x%08X,bytecode_bytes=%llu,fnv1a64=0x%016llX\n", stage,
    version, static_cast<unsigned long long>(size), static_cast<unsigned long long>(hash));
  std::fflush(g_file);
}

void d3d9TraceFrame() {
  if (!g_enabled.load(std::memory_order_relaxed))
    return;
  uint64_t frame = g_frame.fetch_add(1, std::memory_order_relaxed) + 1;
  if (frame % kFramesPerSnapshot)
    return;

  std::lock_guard<std::mutex> lock(g_fileMutex);
  writeSnapshotLocked(frame, "FRAME");
}

void d3d9TraceFinish() {
  g_enabled.store(false, std::memory_order_release);
  std::lock_guard<std::mutex> lock(g_fileMutex);
  if (!g_file)
    return;
  writeSnapshotLocked(g_frame.load(std::memory_order_relaxed), "FINAL");
  std::fclose(g_file);
  g_file = nullptr;
}

}

extern "C" void dxvk_d3d9_trace_configure(const char* path, int enabled) {
  dxvk::d3d9TraceConfigure(path, enabled != 0);
}

extern "C" void dxvk_d3d9_trace_finish(void) {
  dxvk::d3d9TraceFinish();
}
