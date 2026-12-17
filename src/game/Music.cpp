#include "game/Music.hpp"

#include "core/BinaryReader.hpp"

#include <algorithm>
#include <utility>
#include <array>
#include <cctype>

namespace jddvd::game {
namespace {

// File names as the executable lists them (report 31, table at 0x5F389C).
constexpr std::array<std::string_view, kMusicTracks> kTable = {
    "tension\\ambient1.wav", "tension\\ambient2.wav", "tension\\ambient3.wav", "tension\\ambient4.wav",
    "action\\breakbt1.wav",  "action\\breakbt2.wav",  "action\\breakbt3.wav",  "action\\breakbt4.wav",
    "action\\breakbt5.wav",  "action\\breakbt6.wav",  "action\\breakbt7.wav",  "tension\\concrete.wav",
    "action\\dnb1.wav",      "action\\dnb2.wav",      "action\\industr1.wav",  "action\\industr2.wav",
    "action\\industr3.wav",  "action\\lawgiver.wav",  "action\\messiah.wav",   "action\\militar1.wav",
    "action\\militar2.wav",  "tension\\muzak1.wav",   "tension\\muzak2.wav",   "tension\\orchstr1.wav",
    "tension\\tension1.wav", "tension\\tension2.wav", "tension\\tension3.wav", "tension\\tension4.wav",
    "tension\\tension5.wav", "tension\\tension6.wav", "tension\\tension7.wav", "tension\\tension8.wav",
    "tension\\tension9.wav", "tension\\theme1.wav",   "tension\\ambient5.wav", "tension\\muzak3.wav",
    "tension\\muzak4.wav",   "tension\\ambient6.wav", "tension\\ambient7.wav", "tension\\outtakes.wav",
    "tension\\complete.wav", "tension\\orchstr2.wav",
};

} // namespace

std::string_view musicTableName(std::uint32_t track) {
    if (track == 0 || track > kTable.size()) return {};
    return kTable[track - 1];
}

std::string musicFile(std::uint32_t track) {
    const auto name = musicTableName(track);
    if (name.empty()) return {};
    const auto slash = name.find('\\');
    std::string folder(name.substr(0, slash)), file(name.substr(slash + 1));
    folder[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(folder[0])));
    if (file.ends_with(".wav")) file.replace(file.size() - 4, 4, ".bik");
    return "Sounds/Music/" + folder + "/" + file;
}

MusicStream::MusicStream(std::vector<std::byte> data, bool loop) : data_(std::move(data)), loop_(loop) {
    file_ = bink::parse(data_);
    if (file_.tracks.empty()) throw ParseError("Bink file has no audio track");
    const auto& t = file_.tracks.front();
    rate_ = t.sampleRate;
    channels_ = t.channels();
    dct_ = t.usesDct();
    packets_ = bink::audioPackets(file_, data_, 0);
    if (packets_.empty()) throw ParseError("Bink file has no audio packets");
    restart();
}

void MusicStream::restart() {
    decoder_ = std::make_unique<bink::AudioDecoder>(rate_, channels_, dct_);
    next_ = 0;
}

bool MusicStream::next(std::vector<float>& out) {
    if (next_ >= packets_.size()) {
        if (!loop_) return false;
        restart();
        ++loops_;
    }
    const std::size_t from = out.size();
    decoder_->decodePacket(packets_[next_++], out);
    for (std::size_t i = from; i < out.size(); ++i) out[i] = std::clamp(out[i], -1.0f, 1.0f);
    return true;
}

} // namespace jddvd::game
