// Script speech and HUD text: tannoys (ENTI 0x8016), the lines characters
// say on 0x8008 / 0x8009, and the HUD text the script sends player 1
// (0x8011). How the original finds the sound and the words:
//
// * Text tables. LTXT (misc\english.asr) is table 0; the PTXT files in
//   misc\l_text are named tables, looked up by the hash of their name
//   (FUN_00403960): "tannoy" (t_En.asr, loaded with its sounds by 0x515890)
//   and "scripted" (s_En.asr, 0x518210).
// * Sounds. 0x515890 preloads, per level, the speech ids 22000 + n for the
//   tannoy lines n the level uses; 0x518210 preloads 24000 + n for the
//   script lines (SP_00 says lines 0xA3..0xBB with 0x8009 and preloads
//   24161..24189). The speech resources at those ids are named after the
//   level's scripted dialogue ("...\scripted\00_training\..."). So a line n
//   is speech 22000 + n or 24000 + n and string n of the table: the ids and
//   tables are the original's, the pairing of the two is read from those
//   preload lists (inferred, high confidence).
// * Subtitles. The HUD shows type 3 text only with the profile's subtitles
//   on (FUN_004E3B00). That the tannoy and the say-line order post their
//   line as type 3 is inferred: their handlers are not in the export.

#include "engine/AssetBrowser.hpp"

#include "core/FileSystem.hpp"
#include "core/Log.hpp"
#include "formats/asura/Chunks.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

namespace jddvd {

namespace {
asura::Chunk chunkOf(const asura::ResourceEntry& e, const std::vector<std::byte>& data, const char* tag) {
    asura::Chunk c;
    std::copy_n(tag, 4, c.tag.begin());
    c.version = e.chunkVersion;
    c.payload = data;
    return c;
}
} // namespace

// Every PTXT in English (language 0; the game's language comes from the
// registry, FRONTEND.md 3.1) and the English LTXT.
void AssetBrowser::loadTextTables() {
    if (textLoaded_) return;
    textLoaded_ = true;
    std::size_t tables = 0;
    for (const auto& e : index_.chunks()) {
        if (e.chunkTag != "PTXT" && e.chunkTag != "LTXT") continue;
        auto data = asura::ResourceIndex::readData(e);
        if (!data) continue;
        try {
            if (e.chunkTag == "LTXT") {
                const auto name = fs::toLower(e.container.filename().string());
                if (name == "english.asr") mainText_ = asura::decodeLTXT(chunkOf(e, *data, "LTXT"));
                continue;
            }
            auto t = asura::decodePTXT(chunkOf(e, *data, "PTXT"));
            if (t.language != 0) continue;
            textTables_[t.key] = std::move(t.strings);
            ++tables;
        } catch (const std::exception& ex) {
            log::warn("text table in {}: {}", e.container.filename().string(), ex.what());
        }
    }
    log::info("text: {} strings in the main table, {} named tables ({} scripted lines, {} tannoy lines)", mainText_.strings.size(), tables,
              textTables_.contains(asura::textHash("scripted")) ? textTables_[asura::textHash("scripted")].strings.size() : 0,
              textTables_.contains(asura::textHash("tannoy")) ? textTables_[asura::textHash("tannoy")].strings.size() : 0);
}

std::string AssetBrowser::scriptText(std::uint32_t table, std::uint32_t line) const {
    if (table == 0) return mainText_.get(line);
    auto it = textTables_.find(table);
    return it == textTables_.end() ? std::string() : it->second.get(line);
}

bool AssetBrowser::subtitlesOn() const { return controls_ && controls_->subtitles; }

void AssetBrowser::hudText(int type, std::uint32_t line, std::uint32_t table) {
    const auto text = scriptText(table, line);
    log::info("hud text: type {} line {} table 0x{:X}: \"{}\"", type, line, table, text);
    hud_.addText(type, text, subtitlesOn());
}

int AssetBrowser::playSpeech(std::uint32_t id, const std::array<float, 3>* at, float nearD, float farD) {
    const auto* entry = bank_.speech(id);
    if (!entry) {
        log::info("speech {}: not in the speech lists", id);
        return -1;
    }
    if (!mixer_) mixer_ = std::make_unique<AudioMixer>();
    if (!mixer_->ok()) return -1;
    auto& clip = oneShotClips_[std::format("{}|{}", entry->container.generic_string(), entry->dataOffset)];
    if (!clip) {
        if (auto data = asura::ResourceIndex::readData(*entry)) clip = AudioMixer::loadWav(*data);
        if (!clip) return -1;
    }
    float g = 1;
    if (at && farD > 0) {
        const float dx = (*at)[0] - camPos_[0], dy = (*at)[1] - camPos_[1], dz = (*at)[2] - camPos_[2];
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        g = d <= nearD ? 1.0f : d >= farD ? 0.0f : 1.0f - (d - nearD) / std::max(farD - nearD, 1e-3f);
    }
    log::info("speech {}: {} (gain {:.2f})", id, entry->name, g);
    return mixer_->play(clip, false, g * sfxVolume());
}

// A HUD sound (0x1786 when a text line shows): a type 3 sound by id, after
// the level's mappings.
void AssetBrowser::playHudSound(std::uint32_t id) {
    const auto* entry = bank_.sound(id);
    if (!entry) entry = bank_.speech(id);
    if (!entry) return;
    if (!mixer_) mixer_ = std::make_unique<AudioMixer>();
    if (!mixer_->ok()) return;
    auto& clip = oneShotClips_[std::format("{}|{}", entry->container.generic_string(), entry->dataOffset)];
    if (!clip) {
        if (auto data = asura::ResourceIndex::readData(*entry)) clip = AudioMixer::loadWav(*data);
        if (!clip) return;
    }
    mixer_->play(clip, false, sfxVolume());
}

// 0x4B8500: 3 starts the tannoy unless it is playing (it then stays
// "playing" until 4); 4 stops it.
void AssetBrowser::tannoyMessage(Tannoy& t, std::uint16_t type) {
    if (type == 3) {
        if (t.rec.playing) return;
        t.rec.playing = true;
        const float nearD = t.rec.aOn ? t.rec.a0 : t.rec.bOn ? t.rec.b0 : 0;
        const float farD = t.rec.aOn ? t.rec.a1 : t.rec.bOn ? t.rec.b1 : 0;
        log::info("tannoy {}: line {}", t.entityId, t.rec.line);
        t.voice = playSpeech(asura::kTannoySpeechBase + t.rec.line, &t.position, nearD, farD);
        hudText(3, t.rec.line, asura::textHash("tannoy"));
    } else if (type == 4) {
        if (!t.rec.playing) return;
        t.rec.playing = false;
        if (mixer_ && t.voice >= 0) mixer_->stop(t.voice);
        t.voice = -1;
    }
}

} // namespace jddvd
