#include "SimsSimulation/AtomicSaveCommitter.hpp"

#include <cstdio>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>

#ifndef _WIN32
#include <unistd.h>
#endif

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"
#include "Base/Json.hpp"
#include "Base/Path.hpp"
#include "Base/Number.hpp"
#include "Base/Text.hpp"

namespace SimsSimulation {

namespace fs = std::filesystem;

namespace {

struct JournalEntry {
    int Index = 0;
    std::string TargetPath;
    bool HadOriginal = false;
};

std::string JournalDirectory(const std::string& profileRoot) {
    return Base::Path::Combine(Base::GetFullPath(profileRoot), ".save-journal");
}

bool FileExists(const std::string& path) { return Base::FileExists(path); }

void ClearReadOnly(const std::string& path) {
    try {
        std::error_code error;
        fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, error);
    } catch (...) {
    }
}

void DeleteDirectorySafely(const std::string& directory) {
    if (!Base::Directory::Exists(directory)) return;
    try {
        Base::DeleteDirectory(directory, true);
    } catch (...) {
        try {
            std::error_code error;
            for (const auto& entry : fs::recursive_directory_iterator(directory, error))
                if (entry.is_regular_file(error)) ClearReadOnly(entry.path().string());
            Base::DeleteDirectory(directory, true);
        } catch (...) {
        }
    }
}

void WriteFlushedFile(const std::string& path, Base::ByteSpan bytes) {
    std::FILE* file = std::fopen(path.c_str(), "wb");
    if (!file) throw Base::IOException("Could not create " + path);
    const bool written = bytes.empty() || std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size();
    std::fflush(file);
#ifndef _WIN32
    ::fsync(::fileno(file));
#endif
    if (std::fclose(file) != 0 || !written) throw Base::IOException("Could not write " + path);
}

void CopyOverwrite(const std::string& from, const std::string& to) {
    std::error_code error;
    fs::copy_file(from, to, fs::copy_options::overwrite_existing, error);
    if (error) throw Base::IOException("Could not copy " + from + ": " + error.message());
}

void RollbackFromManifest(const std::string& journalDir, const std::string& manifestPath) {
    std::vector<JournalEntry> entries;
    try {
        const auto bytes = Base::ReadAllBytes(manifestPath);
        const auto manifest = Base::Json::Parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        if (const Base::Json* list = manifest.Find("entries"); list && list->IsArray()) {
            for (const auto& item : list->Items()) {
                JournalEntry entry;
                if (const auto* index = item.Find("index")) entry.Index = index->TryInt32().value_or(0);
                if (const auto* target = item.Find("targetPath"); target && target->IsString()) entry.TargetPath = target->GetString();
                if (const auto* had = item.Find("hadOriginal"); had && had->IsBool()) entry.HadOriginal = had->GetBoolean();
                entries.push_back(std::move(entry));
            }
        }
    } catch (...) {
        entries.clear();
    }
    for (const auto& entry : entries) {
        try {
            if (entry.HadOriginal) {
                const std::string backupFile = Base::Path::Combine(journalDir, "orig-" + std::to_string(entry.Index) + ".bin");
                if (!FileExists(backupFile)) continue;
                Base::CreateDirectory(*Base::Path::GetDirectoryName(entry.TargetPath));
                if (FileExists(entry.TargetPath)) ClearReadOnly(entry.TargetPath);
                CopyOverwrite(backupFile, entry.TargetPath);
                ClearReadOnly(entry.TargetPath);
            } else if (FileExists(entry.TargetPath)) {
                ClearReadOnly(entry.TargetPath);
                Base::DeleteFile(entry.TargetPath);
            }
        } catch (...) {
        }
    }
    try {
        if (FileExists(manifestPath)) Base::DeleteFile(manifestPath);
    } catch (...) {
    }
    DeleteDirectorySafely(journalDir);
}

void SweepStaleTempFiles(const std::string& profileRoot) {
    try {
        std::error_code error;
        std::vector<std::string> stale;
        for (const auto& entry : fs::recursive_directory_iterator(profileRoot, error)) {
            if (!entry.is_regular_file(error)) continue;
            if (entry.path().filename().string().find(".save-tmp-") != std::string::npos) stale.push_back(entry.path().string());
        }
        for (const auto& file : stale) {
            try {
                ClearReadOnly(file);
                Base::DeleteFile(file);
            } catch (...) {
            }
        }
    } catch (...) {
    }
}

}  // namespace

const AtomicSaveCommitter::Transaction* AtomicSaveCommitter::InPlace = nullptr;

void AtomicSaveCommitter::Commit(const std::string& profileRoot, const std::vector<StagedWrite>& writes,
                                 const std::vector<std::string>& deletes) {
    if (Base::Trim(profileRoot).empty()) throw Base::ArgumentException("profileRoot");
    const std::string fullProfileRoot = Base::GetFullPath(profileRoot);
    Base::CreateDirectory(fullProfileRoot);
    RecoverIfNeeded(fullProfileRoot, false);

#ifdef _WIN32
    // Windows paths compare without regard to case.
    const auto key = [](std::string path) {
        for (auto& c : path) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
        return path;
    };
#else
    const auto key = [](const std::string& path) -> const std::string& { return path; };
#endif
    std::unordered_map<std::string, Base::ByteSpan> writeMap;
    std::vector<std::string> orderedPaths;
    for (const auto& write : writes) {
        const std::string full = Base::GetFullPath(write.TargetPath);
        if (!writeMap.contains(key(full))) orderedPaths.push_back(full);
        writeMap[key(full)] = write.Bytes;
    }
    std::unordered_set<std::string> deleteSet;
    for (const auto& del : deletes) {
        const std::string full = Base::GetFullPath(del);
        if (writeMap.contains(key(full))) continue;
        if (deleteSet.insert(key(full)).second) orderedPaths.push_back(full);
    }
    if (orderedPaths.empty()) return;

    if (InPlace) {
        InPlace->Begin();
        try {
            for (const auto& path : orderedPaths) {
                if (const auto data = writeMap.find(key(path)); data != writeMap.end()) {
                    Base::CreateDirectory(*Base::Path::GetDirectoryName(path));
                    WriteFlushedFile(path, data->second);
                } else if (FileExists(path)) {
                    Base::DeleteFile(path);
                }
            }
        } catch (...) {
            InPlace->Rollback();
            throw;
        }
        InPlace->Commit();
        return;
    }

    const std::string txId = Base::NewGuidN();
    std::vector<std::pair<std::string, std::string>> stagedTemps;
    const std::string journalDir = JournalDirectory(fullProfileRoot);
    const std::string manifestPath = Base::Path::Combine(journalDir, "manifest.json");
    bool journalSealed = false;

    struct Finally {
        std::vector<std::pair<std::string, std::string>>& Temps;
        const std::string& JournalDir;
        bool& Sealed;
        ~Finally() {
            for (const auto& temp : Temps) {
                if (FileExists(temp.second)) {
                    try {
                        ClearReadOnly(temp.second);
                        Base::DeleteFile(temp.second);
                    } catch (...) {
                    }
                }
            }
            if (!Sealed && Base::Directory::Exists(JournalDir)) DeleteDirectorySafely(JournalDir);
        }
    } finally{stagedTemps, journalDir, journalSealed};

    for (const auto& path : orderedPaths) {
        const auto data = writeMap.find(key(path));
        if (data == writeMap.end()) continue;
        Base::CreateDirectory(*Base::Path::GetDirectoryName(path));
        const std::string tempPath = path + ".save-tmp-" + txId;
        WriteFlushedFile(tempPath, data->second);
        stagedTemps.emplace_back(path, tempPath);
    }

    DeleteDirectorySafely(journalDir);
    Base::CreateDirectory(journalDir);
    Base::Json entries = Base::Json::Array();
    for (std::size_t i = 0; i < orderedPaths.size(); i++) {
        const std::string& target = orderedPaths[i];
        const bool exists = FileExists(target);
        if (exists) {
            const std::string backupFile = Base::Path::Combine(journalDir, "orig-" + std::to_string(i) + ".bin");
            CopyOverwrite(target, backupFile);
            ClearReadOnly(backupFile);
        }
        entries.Add(Base::Json::Object({{"index", static_cast<int>(i)}, {"targetPath", target}, {"hadOriginal", exists}}));
    }
    const Base::Json manifest = Base::Json::Object({{"schemaVersion", 1}, {"txId", txId}, {"entries", std::move(entries)}});
    const std::string manifestText = manifest.ToString();
    const std::string manifestTmp = manifestPath + ".tmp";
    WriteFlushedFile(manifestTmp, Base::ByteSpan(reinterpret_cast<const std::uint8_t*>(manifestText.data()), manifestText.size()));
    Base::MoveFile(manifestTmp, manifestPath, true);
    journalSealed = true;

    try {
        for (const auto& staged : stagedTemps) {
            if (FileExists(staged.first)) ClearReadOnly(staged.first);
            Base::MoveFile(staged.second, staged.first, true);
        }
        for (const auto& deletePath : orderedPaths) {
            if (!deleteSet.contains(key(deletePath))) continue;
            if (FileExists(deletePath)) {
                ClearReadOnly(deletePath);
                Base::DeleteFile(deletePath);
            }
        }
    } catch (...) {
        RollbackFromManifest(journalDir, manifestPath);
        journalSealed = false;
        throw;
    }
    if (FileExists(manifestPath)) Base::DeleteFile(manifestPath);
    journalSealed = false;
    DeleteDirectorySafely(journalDir);
}

bool AtomicSaveCommitter::RecoverIfNeeded(const std::string& profileRoot, bool sweepStaleTemps) {
    if (Base::Trim(profileRoot).empty() || !Base::Directory::Exists(profileRoot)) return false;
    const std::string fullRoot = Base::GetFullPath(profileRoot);
    const std::string journalDir = JournalDirectory(fullRoot);
    const std::string manifestPath = Base::Path::Combine(journalDir, "manifest.json");
    bool recovered = false;
    if (FileExists(manifestPath)) {
        RollbackFromManifest(journalDir, manifestPath);
        recovered = true;
    }
    if (Base::Directory::Exists(journalDir)) DeleteDirectorySafely(journalDir);
    if (recovered || sweepStaleTemps) SweepStaleTempFiles(fullRoot);
    return recovered;
}

}  // namespace SimsSimulation
