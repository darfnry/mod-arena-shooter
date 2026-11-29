#pragma once

// Quartz loader: the game-library window shown when Quartz.exe starts.
// It lists the supported game (Mod Arena Shooter), shows whether it is installed / running,
// and starts it on "Launch". Once the game is up the loader fades out and the overlay takes over.
//
// GDI+ must already be started by the caller. Runs a modal message loop on the calling thread.

namespace quartz {

enum class LoaderResult {
    Launch, // game started (or was already running): continue into the overlay
    Quit    // user closed the loader
};

LoaderResult runLoader();

} // namespace quartz
