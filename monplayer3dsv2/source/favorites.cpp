#include "favorites.h"
#include "metadata.h"
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

const char* FavoritesDB::FILE_PATH = "sdmc:/3ds/MonPlayer3ds/favorites.txt";
const char* FavoritesDB::BASE_PATH = "sdmc:/3ds/MonPlayer3ds/playlists/";

std::string FavoritesDB::pathToKey(const std::string& fullPath) {
    size_t baseLen = strlen(BASE_PATH);
    if (fullPath.size() > baseLen &&
        fullPath.substr(0, baseLen) == BASE_PATH)
        return fullPath.substr(baseLen);
    return fullPath;
}

static bool fileExists(const std::string& p) {
    struct stat st;
    return pathStat(p, &st) == 0;
}

void FavoritesDB::load() {
    keys_.clear();
    FILE* f = fopen(FILE_PATH, "r");
    if (!f) return;

    char line[512];
    bool dirty = false;
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len-1] == '\n' || line[len-1] == '\r'))
            line[--len] = '\0';
        if (len == 0) continue;
        std::string key(line, len);
        std::string fullPath = std::string(BASE_PATH) + key;
        if (!fileExists(fullPath)) { dirty = true; continue; }
        keys_.insert(key);
    }
    fclose(f);
    if (dirty) save();
}

void FavoritesDB::save() const {
    FILE* f = fopen(FILE_PATH, "w");
    if (!f) return;
    for (const auto& k : keys_) {
        fwrite(k.c_str(), 1, k.size(), f);
        fputc('\n', f);
    }
    fflush(f);
    fclose(f);
}

bool FavoritesDB::isLiked(const std::string& key) const {
    return keys_.count(key) > 0;
}

bool FavoritesDB::toggle(const std::string& key) {
    if (keys_.count(key)) {
        keys_.erase(key);
        save();
        return false;
    }
    keys_.insert(key);
    save();
    return true;
}

void FavoritesDB::updateKey(const std::string& oldKey, const std::string& newKey) {
    if (keys_.erase(oldKey) > 0) {
        keys_.insert(newKey);
        save();
    }
}

void FavoritesDB::buildPaths(std::vector<std::string>& out) const {
    out.clear();
    for (const auto& k : keys_)
        out.push_back(std::string(BASE_PATH) + k);
}
