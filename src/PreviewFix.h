#pragma once

// Corrects the smithing menu's "this item will become X" preview, and the confirmation
// dialog's wording, to match what the mod will actually do.
namespace PreviewFix {
    void Install();

    // Re-arms the read-only row probe so it fires once per crafting-menu open.
    void ResetProbe();

    // Starts the frame-retry pass that keeps worn at-ceiling rows enabled while the menu
    // is still assembling itself. Call when a crafting menu opens.
    void OnMenuOpened();
}
