#include "synth.h"

#include "glm/glm.hpp"
#include "glm/gtc/constants.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
    constexpr float RATE = static_cast<float>(SAMPLE_RATE);
    constexpr float LOOP_FADE_SECONDS = 0.5f;

    // White noise: every sample is a new random number. The same row in every run.
    struct Noise
    {
        uint32_t state = 1;

        float next()
        {
            state = state * 1664525u + 1013904223u;
            return static_cast<float>(state >> 8) / static_cast<float>(1u << 23) - 1.0f;
        }
    };
}

namespace
{
    std::vector<float> makeSilence(float seconds)
    {
        return std::vector<float>(static_cast<size_t>(seconds * RATE), 0.0f);
    }

    std::vector<float> makeNoise(float seconds, uint32_t seed)
    {
        Noise noise = {seed};
        std::vector<float> sound = makeSilence(seconds);
        for (float &sample : sound)
            sample = noise.next();
        return sound;
    }

    // Keeps what is slower than hz: each sample goes only a part of the way to the new value.
    void lowPass(std::vector<float> &sound, float hz)
    {
        const float part = 1.0f - std::exp(-glm::two_pi<float>() * hz / RATE);
        float value = 0.0f;
        for (float &sample : sound)
        {
            value += (sample - value) * part;
            sample = value;
        }
    }

    // Keeps what is faster than hz: what is left when the slow part is taken away.
    void highPass(std::vector<float> &sound, float hz)
    {
        std::vector<float> slow = sound;
        lowPass(slow, hz);
        for (size_t i = 0; i < sound.size(); ++i)
            sound[i] -= slow[i];
    }

    // Loud at once, and then e times quieter after each `seconds`.
    void fadeOut(std::vector<float> &sound, float seconds)
    {
        for (size_t i = 0; i < sound.size(); ++i)
            sound[i] *= std::exp(-static_cast<float>(i) / RATE / seconds);
    }

    void scaleTo(std::vector<float> &sound, float peak)
    {
        float highest = 0.0f;
        for (const float sample : sound)
            highest = std::max(highest, std::abs(sample));
        for (float &sample : sound)
            sample *= peak / highest;
    }

    void add(std::vector<float> &sound, const std::vector<float> &other, float volume)
    {
        for (size_t i = 0; i < std::min(sound.size(), other.size()); ++i)
            sound[i] += volume * other[i];
    }

    // A tone that slides from one pitch to another.
    void addSlide(std::vector<float> &sound, float start, float seconds, float fromHz, float toHz, float volume)
    {
        const size_t first = static_cast<size_t>(start * RATE);
        const size_t count = static_cast<size_t>(seconds * RATE);
        float turns = 0.0f;
        for (size_t i = 0; i < count && first + i < sound.size(); ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(count);
            turns += glm::mix(fromHz, toHz, t) / RATE;
            sound[first + i] += volume * std::sin(glm::pi<float>() * t) * std::sin(glm::two_pi<float>() * turns);
        }
    }

    // A struck metal bar: a tone and two higher ones that are no multiples of it and fade sooner.
    void addBell(std::vector<float> &sound, float start, float hz, float volume)
    {
        const float partials[][3] = {{1.0f, 1.0f, 0.9f}, {2.76f, 0.45f, 0.4f}, {5.40f, 0.2f, 0.15f}}; // pitch, volume, seconds
        const size_t first = static_cast<size_t>(start * RATE);
        for (size_t i = first; i < sound.size(); ++i)
        {
            const float time = static_cast<float>(i - first) / RATE;
            const float strike = std::min(time / 0.002f, 1.0f);
            for (const float (&partial)[3] : partials)
                sound[i] += volume * strike * partial[1] * std::exp(-time / partial[2]) * std::sin(glm::two_pi<float>() * hz * partial[0] * time);
        }
    }

    // Lets the last half second fade into the first one and cuts it off, so that the end leads to the start.
    void closeLoop(std::vector<float> &sound)
    {
        const size_t fade = static_cast<size_t>(LOOP_FADE_SECONDS * RATE);
        const size_t length = sound.size() - fade;
        for (size_t i = 0; i < fade; ++i)
        {
            // Noise added to other noise: the squares of the two volumes sum to 1, so it stays as loud as it was.
            const float angle = glm::half_pi<float>() * static_cast<float>(i) / static_cast<float>(fade);
            sound[i] = sound[i] * std::sin(angle) + sound[length + i] * std::cos(angle);
        }
        sound.resize(length);
    }

    // The last moments of a sound that plays once go to 0.
    void closeEnd(std::vector<float> &sound)
    {
        const size_t fade = std::min<size_t>(sound.size(), SAMPLE_RATE / 50);
        for (size_t i = 0; i < fade; ++i)
            sound[sound.size() - 1 - i] *= static_cast<float>(i) / static_cast<float>(fade);
    }

    // What falls down: a dull blow that gets lower, and a crunch on top.
    std::vector<float> makeBlow(float seconds, float hz, float crunchHz, float crunch)
    {
        std::vector<float> sound = makeSilence(seconds);
        float turns = 0.0f;
        for (size_t i = 0; i < sound.size(); ++i)
        {
            const float time = static_cast<float>(i) / RATE;
            turns += hz * (0.6f + 0.8f * std::exp(-time / 0.02f)) / RATE;
            sound[i] = std::sin(glm::two_pi<float>() * turns);
        }
        fadeOut(sound, seconds / 5.0f);
        std::vector<float> grit = makeNoise(seconds, 11);
        lowPass(grit, crunchHz);
        highPass(grit, 300.0f);
        fadeOut(grit, seconds / 8.0f);
        scaleTo(grit, 1.0f);
        add(sound, grit, crunch);
        return sound;
    }

    std::vector<float> makeWind()
    {
        const float seconds = 12.0f;
        std::vector<float> sound = makeNoise(seconds + LOOP_FADE_SECONDS, 3);
        lowPass(sound, 420.0f);
        lowPass(sound, 700.0f);
        highPass(sound, 90.0f);
        // Gusts: whole turns in the loop, so they meet at its ends.
        for (size_t i = 0; i < sound.size(); ++i)
        {
            const float turn = glm::two_pi<float>() * static_cast<float>(i) / RATE / seconds;
            sound[i] *= 0.6f + 0.25f * std::sin(2.0f * turn) + 0.15f * std::sin(5.0f * turn + 1.0f);
        }
        closeLoop(sound);
        return sound;
    }

    std::vector<float> makeBirds()
    {
        std::vector<float> sound = makeSilence(9.0f + LOOP_FADE_SECONDS);
        Noise noise = {77};
        // Songs of a few short chirps each. None reaches the ends of the loop.
        for (float start = 0.6f; start < 8.0f; start += 0.9f + 0.5f * noise.next())
        {
            const float hz = 3100.0f + 900.0f * noise.next();
            const float volume = 0.6f + 0.4f * noise.next();
            const int chirps = 3 + static_cast<int>(2.0f * noise.next());
            for (int i = 0; i < chirps; ++i)
                addSlide(sound, start + 0.13f * static_cast<float>(i), 0.09f, hz * 1.25f, hz * (0.9f + 0.1f * noise.next()), volume);
        }
        closeLoop(sound);
        return sound;
    }

    std::vector<float> makeFlame()
    {
        std::vector<float> sound = makeNoise(5.0f + LOOP_FADE_SECONDS, 5);
        lowPass(sound, 220.0f);
        scaleTo(sound, 0.35f);
        Noise noise = {9};
        for (size_t i = 0; i < sound.size(); ++i)
        {
            // About nine crackles a second, each a few dozen samples long.
            if (noise.next() < 1.0f - 2.0f * 9.0f / RATE)
                continue;
            const float volume = 0.35f + 0.3f * noise.next();
            for (size_t k = 0; k < 90 && i + k < sound.size(); ++k)
                sound[i + k] += volume * noise.next() * std::exp(-static_cast<float>(k) / 18.0f);
        }
        closeLoop(sound);
        return sound;
    }

    std::vector<float> makeStone()
    {
        std::vector<float> sound = makeNoise(3.0f + LOOP_FADE_SECONDS, 21);
        lowPass(sound, 180.0f);
        lowPass(sound, 400.0f);
        // It sticks and slips, about fourteen times a second.
        for (size_t i = 0; i < sound.size(); ++i)
        {
            const float turn = glm::two_pi<float>() * static_cast<float>(i) / RATE;
            sound[i] *= 0.55f + 0.45f * std::sin(14.0f * turn + 2.0f * std::sin(3.0f * turn));
        }
        closeLoop(sound);
        return sound;
    }

    // Three low tones that are nearly the same: together they swell and fade. Each has a whole number of turns in the
    // loop of 4 seconds, so this one needs no fade.
    std::vector<float> makeShadeHum()
    {
        std::vector<float> sound = makeSilence(4.0f);
        for (size_t i = 0; i < sound.size(); ++i)
        {
            const float turn = glm::two_pi<float>() * static_cast<float>(i) / RATE;
            sound[i] = std::sin(110.0f * turn) + 0.8f * std::sin(110.75f * turn) + 0.6f * std::sin(164.5f * turn) + 0.35f * std::sin(220.25f * turn);
        }
        return sound;
    }

    std::vector<float> makeShadeBreath()
    {
        const float seconds = 4.0f;
        std::vector<float> sound = makeNoise(seconds + LOOP_FADE_SECONDS, 31);
        lowPass(sound, 2600.0f);
        highPass(sound, 900.0f);
        for (size_t i = 0; i < sound.size(); ++i)
        {
            const float turn = glm::two_pi<float>() * static_cast<float>(i) / RATE / seconds;
            sound[i] *= 0.55f + 0.45f * std::sin(3.0f * turn);
        }
        closeLoop(sound);
        return sound;
    }
}

bool isLoop(SoundId id)
{
    return id >= SoundId::WIND;
}

std::vector<float> makeSound(SoundId id)
{
    std::vector<float> sound;
    switch (id)
    {
    case SoundId::STEP:
        sound = makeBlow(0.12f, 120.0f, 2400.0f, 0.8f);
        break;
    case SoundId::LAND:
        sound = makeBlow(0.35f, 75.0f, 1500.0f, 0.5f);
        break;
    case SoundId::CHIME:
        sound = makeSilence(3.0f);
        addBell(sound, 0.0f, 523.25f, 1.0f);
        addBell(sound, 0.11f, 783.99f, 0.6f);
        break;
    case SoundId::NOTICE:
        sound = makeSilence(0.9f);
        addSlide(sound, 0.0f, 0.9f, 180.0f, 420.0f, 1.0f);
        addSlide(sound, 0.0f, 0.9f, 191.0f, 446.0f, 0.9f);
        addSlide(sound, 0.1f, 0.8f, 382.0f, 900.0f, 0.35f);
        break;
    case SoundId::CAUGHT:
        sound = makeNoise(1.6f, 41);
        lowPass(sound, 500.0f);
        fadeOut(sound, 0.45f);
        scaleTo(sound, 0.6f);
        addSlide(sound, 0.0f, 1.5f, 160.0f, 38.0f, 1.0f);
        break;
    case SoundId::MORNING:
    {
        // The chord of the lanterns' notes, one after the other.
        sound = makeSilence(5.0f);
        const float notes[] = {261.63f, 392.0f, 523.25f, 659.26f, 783.99f, 1046.5f};
        for (size_t i = 0; i < std::size(notes); ++i)
            addBell(sound, 0.16f * static_cast<float>(i), notes[i], 1.0f);
        break;
    }
    case SoundId::WIND:
        sound = makeWind();
        break;
    case SoundId::BIRDS:
        sound = makeBirds();
        break;
    case SoundId::FLAME:
        sound = makeFlame();
        break;
    case SoundId::STONE:
        sound = makeStone();
        break;
    case SoundId::SHADE_HUM:
        sound = makeShadeHum();
        break;
    case SoundId::SHADE_BREATH:
        sound = makeShadeBreath();
        break;
    case SoundId::COUNT:
        return sound;
    }
    if (!isLoop(id))
        closeEnd(sound);
    // All as loud as they can be: how loud each is in the game is the mixer's to say (gameSounds.cpp).
    scaleTo(sound, 0.9f);
    return sound;
}
