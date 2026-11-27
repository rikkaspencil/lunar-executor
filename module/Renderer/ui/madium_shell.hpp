#pragma once

// Madium-style executor shell.
//
// Experimental replacement for the Lunar window. It is gated behind a flag so
// the existing UI keeps working untouched:
//
//   - create ui.txt next to Lunar-Module.dll (contents "1" or empty enables it,
//     contents starting with 0/n/f disables it), or
//   - set module::core::graphics::ui::madium::force_enabled to true before the
//     first frame.
//
// Hotkeys: INSERT (already wired in graphics.cpp) and RightCtrl (polled here,
// self-contained, no changes to the WndProc).

namespace module::core::graphics::ui::madium
{
    // Hard override. Checked before the flag file.
    extern bool force_enabled;

    // True when the shell owns the UI for this process. Flag is read once.
    bool enabled();
    void set_enabled(bool value);

    // Sets up the editor and starts the RightCtrl watcher when enabled.
    // Called once from c_ui::initialize().
    void initialize();

    // Stops the watcher. The DLL normally lives until process exit.
    void shutdown();

    // Draws the shell. c_ui::draw() dispatches here when enabled().
    void draw();
}
