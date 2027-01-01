// clang-format off
#pragma once

#include "followCamera.h"
#include "game.h"

#include <cstdint>
#include <memory>

// What the game sounds like. miniaudio mixes the sounds and plays them on a thread of its own; RASM has no part in it.
// Each frame this only says where things are and what has just happened.

class GameSounds
{
public:
    // Plays on the default device. With a path it writes a WAV file instead, in the game's time and not the clock's.
                            GameSounds(const Game& game, const char* wavPath);
                            ~GameSounds();
                            GameSounds(const GameSounds&) = delete;
    GameSounds&             operator=(const GameSounds&) = delete;

    // Once a frame, after the game and the camera. steps: the paws that came down since the start, day: 0 to 1.
    void                    update(const Game& game, const FollowCamera& camera, uint32_t steps, float day, float seconds);
    void                    toggleMute();
    bool                    isFileWhole() const;                    // with a path: every sound until now is in the file

private:
    struct Impl;
    std::unique_ptr<Impl>   mImpl;                                  // null without a device: the game is silent
};
// clang-format on
