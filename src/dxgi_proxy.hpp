#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace dsfix {

// Thread-safe one-time loader for the real System32\dxgi.dll (or ChainLoadDll if configured)
void EnsureRealDxgi();

// Ensures mod hooks are initialized once outside DllMain loader lock
void EnsureModInitialized();

} // namespace dsfix
