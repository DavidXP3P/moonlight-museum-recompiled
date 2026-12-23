// Aggregate loader: everything a port needs from the ROM, with every
// cross-reference resolved and checked.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "bpe.hpp"
#include "media.hpp"
#include "objects.hpp"
#include "stage.hpp"

namespace mmr {

struct Issue {
    enum Level { Info, Warning, Error } level;
    std::string where;
    std::string what;
};

struct RoomData {
    const Room* room = nullptr;
    PlacementList placement;
    CollisionMap collision{0, 0};
};

struct StageData {
    Stage stage;
    Bytes tiles;                         // unpacked tile set
    int metatile_count = 0;
    Room background;
    ExitList exits;
    std::vector<RoomData> rooms;         // parallel to stage.rooms
};

class GameData {
public:
    /// Loads and resolves everything; structural failures throw FormatError,
    /// soft inconsistencies are collected in issues().
    explicit GameData(const Rom& rom);

    const Rom& rom() const { return rom_; }
    const FooterInfo& footer() const { return footer_; }
    const std::vector<StageData>& stages() const { return stages_; }
    const std::vector<bpe::Stream>& streams() const { return streams_; }
    const std::vector<Script>& scripts() const { return scripts_; }
    const std::vector<fmt::TriggerEntry>& triggers() const { return triggers_; }
    const std::vector<SoundEntry>& sounds() const { return sounds_; }
    const std::vector<Sample>& samples() const { return samples_; }
    const std::vector<Interaction>& interactions() const { return interactions_; }
    const std::vector<Issue>& issues() const { return issues_; }
    int error_count() const;

    const StageData* find_stage(int world, int stage) const;

private:
    void resolve();
    void issue(Issue::Level l, std::string where, std::string what) { issues_.push_back({l, std::move(where), std::move(what)}); }

    const Rom& rom_;
    FooterInfo footer_;
    std::vector<StageData> stages_;
    std::vector<bpe::Stream> streams_;
    std::vector<Script> scripts_;
    std::vector<fmt::TriggerEntry> triggers_;
    std::vector<SoundEntry> sounds_;
    std::vector<Sample> samples_;
    std::vector<Interaction> interactions_;
    std::vector<Issue> issues_;
};

std::string hex(unsigned v, int width = 4);

}  // namespace mmr
