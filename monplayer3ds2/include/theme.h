#pragma once
#include <string>
#include <map>
#include <cstdint>

// Sistema de temas: empieza simple (clave=valor en theme.cfg),
// ampliable a layout completo despues sin romper temas viejos.
//
// Estructura de un tema en la SD:
//   sdmc:/music3ds/themes/<nombre>/
//       theme.cfg              <- configuracion (colores, posiciones)
//       background_top.png     (opcional)
//       background_bottom.png  (opcional)
//
// theme.cfg usa lineas "clave = valor". Lineas con # son comentarios.
// Claves desconocidas se ignoran: un tema nuevo no rompe en una version
// vieja de la app, y viceversa. Asi el formato es ampliable.

struct Color {
    uint8_t r, g, b, a;
    Color(uint8_t r=255, uint8_t g=255, uint8_t b=255, uint8_t a=255)
        : r(r), g(g), b(b), a(a) {}
    // citro2d usa color en formato ABGR de 32 bits.
    uint32_t abgr() const {
        return ((uint32_t)a<<24)|((uint32_t)b<<16)|((uint32_t)g<<8)|r;
    }
};

class Theme {
public:
    Theme();

    // Carga sdmc:/music3ds/themes/<name>/theme.cfg
    // Si falla, mantiene defaults. Devuelve true si cargo algo.
    bool load(const std::string& name);

    int         getInt(const std::string& key, int def) const;
    float       getFloat(const std::string& key, float def) const;
    Color       getColor(const std::string& key, Color def) const;
    std::string getString(const std::string& key, const std::string& def) const;

    const std::string& name() const { return name_; }

    // Cuantas canciones previas/siguientes muestra la vista superior.
    // Definido por el tema, como pediste.
    int prevVisible() const { return getInt("layout.prev_visible", 1); }
    int nextVisible() const { return getInt("layout.next_visible", 1); }

private:
    std::string name_;
    std::map<std::string, std::string> values_;
    static Color parseColor(const std::string& s, Color def);
};
