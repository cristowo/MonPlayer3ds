#pragma once
#include <citro2d.h>
#include <vector>
#include "theme.h"

struct TeParam {
    const char* key;
    const char* label;
    bool    isColor;
    Color   colorVal;
    Color   colorDef;
    float   numVal;
    float   numDef;
    float   numMin;
    float   numMax;
    float   numStep;
};

struct ThemeEditorState {
    std::vector<TeParam> params;
    int  sel      = 0;
    int  scroll   = 0;
    int  comp     = 0;    // componente activo: 0=R 1=G 2=B
    bool modified = false;
    // Scroll tactil por arrastre de la lista
    float scrollF      = 0.f;   // posicion de scroll suave (en filas)
    float touchStartY  = 0.f;
    float touchLastY   = 0.f;
    bool  touchMoved   = false;
};

// Carga los parametros del tema actual (o defaults si no hay archivo).
void teInit(ThemeEditorState& st, const Theme& theme);

// Escribe sdmc:/music3ds/themes/default/theme.cfg
bool teSave(const ThemeEditorState& st);

// Procesa input. Devuelve false cuando el usuario sale (START=guardar, B=cancelar).
// outSaved=true si se guardo el archivo.
bool teUpdate(ThemeEditorState& st, u32 kDown, u32 kHeld, bool& outSaved);

// Dibujo en pantalla superior (llamar entre SceneBegin(top) y SceneBegin(bot)).
void teDrawTop(C2D_TextBuf buf, const ThemeEditorState& st);

// Dibujo en pantalla inferior.
void teDrawBot(C2D_TextBuf buf, const ThemeEditorState& st);
