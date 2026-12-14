#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Simulation/SimulationCareerHost.hpp"

namespace SimsEngine::Formats {

enum class JobTextKind { Title, Description, Offer };

// Parses CARR career tracks and school grade strings from work.iff.
class CareerCatalog : public SimsEngine::Simulation::ISimulationCareerHost {
public:
    std::vector<int> CareerTable() const override { return ids_; }
    bool CareerExists(std::int16_t career) const override { return tracks_.contains(career); }

    std::optional<std::string> TrackName(std::int16_t career) const;
    std::optional<std::string> JobTitle(std::int16_t career, std::int16_t level) const;
    std::optional<std::string> JobOffer(std::int16_t career, int level) const;
    std::optional<std::string> JobString(std::int16_t career, int index, std::uint8_t language) const;
    std::optional<std::string> JobText(std::int16_t career, int level, JobTextKind kind, bool female,
                                       std::uint8_t language) const;
    std::optional<std::string> GradeString(int performance, std::uint8_t language) const;
    std::optional<std::int16_t> JobData(std::int16_t career, std::int16_t level, std::int16_t field) const override;
    bool TryGetCareerUniform(std::int16_t career, std::int16_t level, bool female, std::string& meshTemplate,
                             std::string& skinTemplate) const override;

    static CareerCatalog Read(std::shared_ptr<const IffFile> file);
    CareerCatalog WithExtraCareers(const std::shared_ptr<const IffFile>& extra) const;

private:
    struct Level {
        std::vector<int> Requirements;
        std::vector<int> MotiveDeltas;
        int Salary = 0;
        int StartHour = 0;
        int EndHour = 0;
        int CarType = 0;
        std::string MaleUniformMesh;
        std::string FemaleUniformMesh;
        std::string UniformSkin;
    };
    struct Track {
        std::uint16_t Id = 0;
        std::string Name;
        std::vector<std::string> JobNames;
        std::vector<Level> Levels;
        std::shared_ptr<const IffFile> Strings;
    };

    static constexpr std::uint16_t SchoolGradeStringTableId = 0x1001;

    CareerCatalog(std::shared_ptr<const IffFile> file, std::unordered_map<std::int16_t, Track> tracks, std::vector<int> ids)
        : tracks_(std::move(tracks)), ids_(std::move(ids)), file_(std::move(file)) {}
    const Track* FindTrack(std::int16_t career) const;
    static Track ReadTrack(const IffFile& file, const IffChunk& chunk);

    std::unordered_map<std::int16_t, Track> tracks_;
    std::vector<int> ids_;
    std::shared_ptr<const IffFile> file_;
};

}  // namespace SimsEngine::Formats
