#include "gameSounds.h"

#include "synth.h"

#include "miniaudio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

namespace
{
    constexpr float NEAR_DISTANCE = 1.5f; // m: as loud as it gets; twice as far is half as loud
    constexpr uint32_t STEP_VOICES = 4;   // a step may begin while the last ones still sound
    constexpr float MASTER_VOLUME = 0.9f; // the sum of all sounds stays under 1 when a shade is at the fox's ear and catches it
    // Each lantern's chime is the next note of this scale.
    constexpr float LANTERN_NOTES[LANTERN_COUNT] = {1.0f, 9.0f / 8.0f, 5.0f / 4.0f, 3.0f / 2.0f, 5.0f / 3.0f};

    // One sound that can play, with its own place in the samples. Sounds that play at the same time are voices of their own.
    struct Voice
    {
        ma_audio_buffer_ref samples;
        ma_sound sound;
    };
}

struct GameSounds::Impl
{
    ma_engine engine;
    std::vector<float> samples[SOUND_COUNT];

    Voice steps[STEP_VOICES];
    Voice land;
    Voice chimes[LANTERN_COUNT];
    Voice notices[SHADE_COUNT];
    Voice caught;
    Voice morning;
    Voice wind;
    Voice birds;
    Voice flames[LANTERN_COUNT];
    Voice stone;
    Voice hums[SHADE_COUNT];
    Voice breaths[SHADE_COUNT];
    std::vector<Voice *> voices; // all of them

    // What was heard of the last frame, to tell what is new in this one.
    Game before;
    uint32_t stepCount = 0;
    float free[SHADE_COUNT] = {};  // 0 to 1: how free the way is from each shade to the ears
    float chase[SHADE_COUNT] = {}; // 0 to 1: how angry it sounds
    uint32_t random = 1;
    bool muted = false;

    bool writes = false;
    bool failed = false; // the file misses a part
    ma_encoder file;
    double unwritten = 0.0; // samples
    std::vector<float> mix;
    std::vector<int16_t> written;
};

namespace
{
    void setPosition(Voice &voice, const glm::vec3 &position)
    {
        ma_sound_set_position(&voice.sound, position.x, position.y, position.z);
    }

    // Volumes are fades. A volume that jumps clicks, and a fade is what miniaudio takes from another thread while its own
    // one plays: ma_sound_set_volume writes what that thread reads. -1: from the volume it has now.
    void setVolume(Voice &voice, float volume)
    {
        ma_sound_set_fade_in_pcm_frames(&voice.sound, -1.0f, volume, SAMPLE_RATE / 60);
    }

    // From its start, also when it still plays.
    void play(Voice &voice, float volume, float pitch)
    {
        ma_sound_set_fade_in_pcm_frames(&voice.sound, volume, volume, 1);
        ma_sound_set_pitch(&voice.sound, pitch);
        // A sound that ran out still counts as playing until the next block, which would end the new start with it.
        ma_sound_stop(&voice.sound);
        ma_sound_seek_to_pcm_frame(&voice.sound, 0);
        ma_sound_start(&voice.sound);
    }

    // No two steps are the same.
    float getRandom(uint32_t &state)
    {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / static_cast<float>(1u << 24);
    }
}

GameSounds::GameSounds(const Game &game, const char *wavPath)
    : mImpl(std::make_unique<Impl>())
{
    Impl &impl = *mImpl;
    ma_engine_config config = ma_engine_config_init();
    config.channels = 2;
    config.sampleRate = SAMPLE_RATE;
    config.noDevice = wavPath != nullptr;
    config.noAutoStart = MA_TRUE;
    if (ma_engine_init(&config, &impl.engine) != MA_SUCCESS)
    {
        std::fprintf(stderr, "No sound: no audio device could be opened.\n");
        mImpl.reset();
        return;
    }
    if (wavPath != nullptr)
    {
        const ma_encoder_config format = ma_encoder_config_init(ma_encoding_format_wav, ma_format_s16, 2, SAMPLE_RATE);
        impl.writes = ma_encoder_init_file(wavPath, &format, &impl.file) == MA_SUCCESS;
        if (!impl.writes)
            std::fprintf(stderr, "No sound: '%s' could not be written.\n", wavPath);
    }

    for (uint32_t i = 0; i < SOUND_COUNT; ++i)
        impl.samples[i] = makeSound(static_cast<SoundId>(i));
    const auto create = [&](Voice &voice, SoundId id, bool inWorld)
    {
        const std::vector<float> &samples = impl.samples[static_cast<uint32_t>(id)];
        ma_audio_buffer_ref_init(ma_format_f32, 1, samples.data(), samples.size(), &voice.samples);
        voice.samples.sampleRate = SAMPLE_RATE;
        ma_sound_init_from_data_source(&impl.engine, &voice.samples, inWorld ? 0 : MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &voice.sound);
        ma_sound_set_min_distance(&voice.sound, NEAR_DISTANCE);
        impl.voices.push_back(&voice);
        if (isLoop(id))
        {
            ma_sound_set_looping(&voice.sound, MA_TRUE);
            ma_sound_set_fade_in_pcm_frames(&voice.sound, 0.0f, 0.0f, 1);
            ma_sound_start(&voice.sound);
        }
    };
    for (Voice &step : impl.steps)
        create(step, SoundId::STEP, true);
    create(impl.land, SoundId::LAND, true);
    create(impl.caught, SoundId::CAUGHT, false);
    create(impl.morning, SoundId::MORNING, false);
    create(impl.wind, SoundId::WIND, false);
    create(impl.birds, SoundId::BIRDS, false);
    create(impl.stone, SoundId::STONE, true);
    const Box &gate = game.level.boxes[game.level.gate];
    setPosition(impl.stone, 0.5f * (gate.min + gate.max));
    for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
    {
        create(impl.chimes[i], SoundId::CHIME, true);
        create(impl.flames[i], SoundId::FLAME, true);
        setPosition(impl.chimes[i], game.level.lanterns[i]);
        setPosition(impl.flames[i], game.level.lanterns[i]);
    }
    for (uint32_t i = 0; i < SHADE_COUNT; ++i)
    {
        create(impl.notices[i], SoundId::NOTICE, true);
        create(impl.hums[i], SoundId::SHADE_HUM, true);
        create(impl.breaths[i], SoundId::SHADE_BREATH, true);
    }
    impl.before = game;
    // A sound keeps one fade that waits for the next block, and the loops' first one, to silence, would be replaced by the
    // first update's, which starts at the volume the loop has: 1. So a few samples are mixed before anyone listens.
    float unheard[2 * 64];
    ma_engine_read_pcm_frames(&impl.engine, unheard, std::size(unheard) / 2, nullptr);
    ma_engine_set_volume(&impl.engine, MASTER_VOLUME);
    if (wavPath == nullptr)
        ma_engine_start(&impl.engine);
}

GameSounds::~GameSounds()
{
    if (!mImpl)
        return;
    for (Voice *voice : mImpl->voices)
        ma_sound_uninit(&voice->sound);
    ma_engine_uninit(&mImpl->engine);
    if (mImpl->writes)
        ma_encoder_uninit(&mImpl->file);
}

void GameSounds::update(const Game &game, const FollowCamera &camera, uint32_t steps, float day, float seconds)
{
    if (!mImpl)
        return;
    Impl &impl = *mImpl;
    // The game started again: what is different now did not happen.
    if (game.seconds < impl.before.seconds)
        impl.before = game;
    const Game &before = impl.before;

    // The ears are at the fox and not at the camera, so what is near the fox is loud. They look where the camera looks, so
    // what is on the right of the picture is on the right.
    const glm::vec3 ears = game.fox.position + glm::vec3(0.0f, FOX_HEIGHT, 0.0f);
    const glm::vec3 forward = camera.getForward();
    ma_engine_listener_set_position(&impl.engine, 0, ears.x, ears.y, ears.z);
    ma_engine_listener_set_direction(&impl.engine, 0, forward.x, forward.y, forward.z);

    const float speed = glm::length(glm::vec2(game.fox.velocity.x, game.fox.velocity.z)) / FOX_RUN_SPEED;
    if (steps != impl.stepCount)
    {
        Voice &step = impl.steps[steps % STEP_VOICES];
        setPosition(step, game.fox.position);
        play(step, (0.10f + 0.16f * std::min(speed, 1.0f)) * (0.8f + 0.4f * getRandom(impl.random)), 0.85f + 0.3f * getRandom(impl.random));
        impl.stepCount = steps;
    }
    if (before.fox.sinceGround > 0.15f && game.fox.sinceGround == 0.0f)
    {
        setPosition(impl.land, game.fox.position);
        play(impl.land, std::min(0.3f + 0.4f * before.fox.sinceGround, 0.8f), 1.0f);
    }

    for (uint32_t i = 0; i < LANTERN_COUNT; ++i)
    {
        if (game.lanterns[i].lit && !before.lanterns[i].lit)
            play(impl.chimes[i], 0.6f, LANTERN_NOTES[countLit(game) - 1]);
        setVolume(impl.flames[i], 0.5f * game.lanterns[i].flame);
    }

    for (uint32_t i = 0; i < SHADE_COUNT; ++i)
    {
        const Shade &shade = game.shades[i];
        const glm::vec3 mouth = shade.position + glm::vec3(0.0f, 0.9f * SHADE_HEIGHT, 0.0f);
        const bool chases = shade.state == ShadeState::CHASE;
        if (chases && before.shades[i].state == ShadeState::PATROL)
        {
            setPosition(impl.notices[i], mouth);
            play(impl.notices[i], 0.7f, 1.0f);
        }
        // Both follow in about a fifth of a second. A voice that jumps sounds like a mistake.
        const float part = 1.0f - std::exp(-seconds / 0.2f);
        impl.free[i] += ((castRay(game.level.boxes, mouth, ears, 0.0f) == 1.0f ? 1.0f : 0.0f) - impl.free[i]) * part;
        impl.chase[i] += ((chases ? 1.0f : 0.0f) - impl.chase[i]) * part;
        const float volume = shade.strength * (0.3f + 0.25f * impl.chase[i]);
        setPosition(impl.hums[i], mouth);
        setPosition(impl.breaths[i], mouth);
        setVolume(impl.hums[i], volume);
        setVolume(impl.breaths[i], volume * impl.free[i]);
        ma_sound_set_pitch(&impl.hums[i].sound, 1.0f + 0.35f * impl.chase[i]);
        ma_sound_set_pitch(&impl.breaths[i].sound, 1.0f + 0.35f * impl.chase[i]);
    }
    if (game.caught > 0.0f && before.caught == 0.0f)
        play(impl.caught, 0.6f, 1.0f);

    setVolume(impl.stone, game.gateOpen > 0.0f && game.gateOpen < 1.0f ? 0.9f : 0.0f);
    if (game.won && !before.won)
        play(impl.morning, 0.6f, 1.0f);
    setVolume(impl.wind, 0.10f + 0.12f * (1.0f - day));
    setVolume(impl.birds, 0.10f * day * day);
    impl.before = game;

    if (!impl.writes)
        return;
    impl.unwritten += static_cast<double>(seconds) * SAMPLE_RATE;
    const ma_uint64 count = static_cast<ma_uint64>(impl.unwritten);
    impl.unwritten -= static_cast<double>(count);
    impl.mix.resize(2 * count);
    impl.written.resize(2 * count);
    ma_engine_read_pcm_frames(&impl.engine, impl.mix.data(), count, nullptr);
    ma_pcm_f32_to_s16(impl.written.data(), impl.mix.data(), 2 * count, ma_dither_mode_none);
    ma_uint64 done = 0;
    ma_encoder_write_pcm_frames(&impl.file, impl.written.data(), count, &done);
    impl.failed = impl.failed || done != count;
}

bool GameSounds::isFileWhole() const
{
    return mImpl && mImpl->writes && !mImpl->failed;
}

void GameSounds::toggleMute()
{
    if (!mImpl)
        return;
    mImpl->muted = !mImpl->muted;
    ma_engine_set_volume(&mImpl->engine, mImpl->muted ? 0.0f : MASTER_VOLUME);
}
