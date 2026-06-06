#pragma once
#include <string>
#include <set>
#include <vector>

// Persiste "me gusta" como pares folder/archivo en sdmc:/music3ds/favorites.txt.
// No copia archivos: solo guarda referencias. Las referencias a archivos que ya
// no existen en disco se eliminan silenciosamente al cargar.
// Clave de cada entrada: "carpeta/archivo.ext" (relativo a sdmc:/music3ds/playlists/).
class FavoritesDB {
public:
    static const char* BASE_PATH;   // "sdmc:/music3ds/playlists/"

    // Extrae la clave "carpeta/archivo.ext" de una ruta completa.
    static std::string pathToKey(const std::string& fullPath);

    // Lee el archivo de favoritos. Descarta entradas cuyo archivo ya no exista.
    // Si descarto alguna, guarda automaticamente el archivo limpio.
    void load();

    void save() const;

    bool isLiked(const std::string& key) const;

    // Alterna el estado de una clave. Devuelve true si quedo en "me gusta".
    bool toggle(const std::string& key);

    // Actualiza una clave cuando se mueve una cancion (oldKey -> newKey).
    // No hace nada si oldKey no estaba en favoritos.
    void updateKey(const std::string& oldKey, const std::string& newKey);

    int count() const { return (int)keys_.size(); }
    const std::set<std::string>& keys() const { return keys_; }

    // Llena `out` con las rutas completas de todos los favoritos.
    void buildPaths(std::vector<std::string>& out) const;

private:
    std::set<std::string> keys_;
    static const char* FILE_PATH;
};
