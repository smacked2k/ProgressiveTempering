#pragma once

#include "SKSEMenuFramework.h"

using namespace ImGuiMCP;

// In-game settings menu, rendered by SKSE Menu Framework. The framework is a SOFT
// dependency: the header resolves its exports at runtime, so IsInstalled() is false and
// Register() is a no-op when it isn't present. Nothing else in the mod depends on it.
namespace PTUI {
    void Register();

    void __stdcall RenderStepping();
    void __stdcall RenderBreakChance();
    void __stdcall RenderFailure();
    void __stdcall RenderCraftingMenu();
}
