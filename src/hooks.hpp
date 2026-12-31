#pragma once
#include "scanner.hpp"

namespace dsfix {

// Atomically replaces a vtable slot in .rdata after verifying it points into .text
bool PatchVTableSlot(const char* label, const PeImage& exe, uintptr_t slotRva, void* hookFn, void** outOrig);

// Top-level orchestrator (runs once outside DllMain loader lock)
void InstallAllHooks();
void ShutdownAllHooks();

// Individual subsystems (independent; failure in one does not affect others)
bool InstallMenuHooks(const PeImage& exe);
bool InstallHudHooks(const PeImage& exe);
bool InstallLightHooks(const PeImage& exe);
bool InstallDlssHooks(const PeImage& exe);
void ShutdownDlssHooks();

} // namespace dsfix
