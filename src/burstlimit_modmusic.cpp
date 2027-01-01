// The music of a mod's stage (burstlimit_modstage.cpp): stage.toml's
//   music = "stage.aix"      a CRI AIX in the mod's folder, laid out as the game's own (48 kHz, 3 stereo ADX
//                            streams: front, surround, centre + LFE; an intro and a looping segment)
// The game plays music from BGM.AFS by file number (sub_8210BCA0: r3 = the player, r4 = the music id, 0x825202A8 the
// id's file). When the fight on the mod's stage starts its base stage's music, the player gets the id of a long track
// no stage plays (SBGM_01_E_I) instead, and BGM.AFS - served through a file overlay - has the mod's file in that
// track's place until the game starts any other music. So volume, pause, fades, stop and loop stay the game's own,
// and nothing changes on disk or for the other stages.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

#include <rex/filesystem.h>
#include <rex/filesystem/file_overlay.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/ppc/context.h>
#include <rex/ppc/function.h>

#include "burstlimit_modstage.h"

namespace {

using rex::filesystem::FileAccess;
using rex::filesystem::FileHandle;

constexpr uint32_t kCarrierId = 37;           // SBGM_01_E_I, 40 MB
constexpr uint32_t kFileOfId = 0x825202A8;    // u32 per music id: its number in BGM.AFS
constexpr uint32_t kMusicOfStage = 0x8200B434;  // u16 per stage: its music id

uint32_t Le32(const uint8_t* p) {
  return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

struct Track {
  std::unique_ptr<FileHandle> file;
  uint64_t size = 0;
  uint64_t position = 0;  // the carrier's place in BGM.AFS
  uint64_t room = 0;
};

class MusicArchive final : public rex::filesystem::FileOverlay {
 public:
  bool Open(const std::filesystem::path& path) {
    std::error_code ec;
    size_ = std::filesystem::file_size(path, ec);
    if (ec) return false;
    original_ = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
    return original_ != nullptr;
  }

  // Where file `number` of the archive is.
  bool Entry(uint32_t number, uint64_t& position, uint64_t& size) const {
    uint8_t head[8], entry[8];
    size_t read = 0;
    if (!original_->Read(0, head, 8, &read) || read != 8 || std::memcmp(head, "AFS", 4) != 0 ||
        number >= Le32(head + 4) || !original_->Read(8 + 8 * size_t(number), entry, 8, &read) || read != 8) {
      return false;
    }
    position = Le32(entry);
    size = Le32(entry + 4);
    return position + size <= size_;
  }

  void Play(std::shared_ptr<Track> track) {
    std::lock_guard lock(mutex_);
    track_ = std::move(track);
  }

  uint64_t size() const override { return size_; }

  bool Read(uint64_t offset, void* buffer, size_t length, size_t* out_bytes_read) override {
    *out_bytes_read = 0;
    if (offset >= size_) return true;
    length = size_t(std::min<uint64_t>(length, size_ - offset));
    auto* out = static_cast<uint8_t*>(buffer);
    size_t read = 0;
    if (!original_->Read(size_t(offset), out, length, &read) || read != length) return false;
    std::shared_ptr<Track> track;
    {
      std::lock_guard lock(mutex_);
      track = track_;
    }
    if (track) {
      const uint64_t from = std::max(offset, track->position);
      const uint64_t to = std::min(offset + length, track->position + track->room);
      if (from < to) {
        std::memset(out + (from - offset), 0, size_t(to - from));
        const uint64_t end = std::min(to, track->position + track->size);
        if (from < end && (!track->file->Read(size_t(from - track->position), out + (from - offset),
                                              size_t(end - from), &read) ||
                           read != size_t(end - from))) {
          REXLOG_ERROR("Mod stage: reading its music failed");
          return false;
        }
      }
    }
    *out_bytes_read = length;
    return true;
  }

 private:
  std::unique_ptr<FileHandle> original_;
  uint64_t size_ = 0;
  std::mutex mutex_;
  std::shared_ptr<Track> track_;
};

std::shared_ptr<MusicArchive> g_archive;  // set once, before the game's files are mounted

std::shared_ptr<Track> OpenTrack(const std::filesystem::path& path, uint32_t number) {
  auto track = std::make_shared<Track>();
  std::error_code ec;
  track->size = std::filesystem::file_size(path, ec);
  if (ec) return nullptr;
  track->file = FileHandle::OpenExisting(path, FileAccess::kFileReadData);
  uint8_t magic[4] = {};
  size_t read = 0;
  if (!track->file || !track->file->Read(0, magic, 4, &read) || read != 4 || std::memcmp(magic, "AIXF", 4) != 0 ||
      !g_archive->Entry(number, track->position, track->room) || track->size > track->room) {
    return nullptr;
  }
  return track;
}

}  // namespace

std::shared_ptr<rex::filesystem::FileOverlay> BurstLimitModMusicArchive(const std::filesystem::path& bgm_afs) {
  auto archive = std::make_shared<MusicArchive>();
  if (!archive->Open(bgm_afs)) return nullptr;
  g_archive = archive;
  return archive;
}

// Starts music r4 on the stream player r3 (every music start of the game goes through here).
REX_EXTERN(__imp__sub_8210BCA0);
extern "C" REX_FUNC(sub_8210BCA0) {
  const uint32_t id = ctx.r4.u32;
  if (g_archive) {
    std::shared_ptr<Track> track;
    uint32_t stage = 0;
    std::filesystem::path path;
    if (BurstLimitModStageMusic(stage, path) &&
        id == rex::memory::load_and_swap<uint16_t>(base + kMusicOfStage + 2 * stage)) {
      const uint32_t number = rex::memory::load_and_swap<uint32_t>(base + kFileOfId + 4 * kCarrierId);
      track = OpenTrack(path, number);
      if (track) {
        ctx.r4.u64 = kCarrierId;
        REXLOG_INFO("Mod stage: plays its own music ({} bytes) in place of music {}", track->size, id);
      } else {
        REXLOG_WARN("Mod stage: its music isn't an AIX file that fits - the base stage's plays");
      }
    }
    g_archive->Play(std::move(track));
  }
  __imp__sub_8210BCA0(ctx, base);
}
