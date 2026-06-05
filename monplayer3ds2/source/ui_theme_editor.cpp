// ui_theme_editor.cpp — adaptado de v1 para MonPlayer3DS v2.
//
// El editor solo gestiona COLORES y layout (tam/radio de caratula). Los ajustes
// de comportamiento (show_filename, resume_on_headphone, save_playback_pos)
// viven en la pestaña Ajustes; teSave los preserva al reescribir theme.cfg.
// Navegacion con auto-repeat (mantener arriba/abajo o izq/der repite).
//
// Usado desde:
//   main.cpp         — teInit / teUpdate / teDrawTop / teDrawBot (modal editor)
//   ui_tab_settings  — dispara openThemeEditor=true para que main abra el modal

#include "ui_theme_editor.h"
#include "ui_common.h"   // uiDrawRoundRect, uiDrawRoundRectBorder, uiSnapCoord
#include <3ds.h>
#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <fstream>

// ---------------------------------------------------------------------------
// Parametros editables (v2 agrega los dos settings al final)
// ---------------------------------------------------------------------------
static const struct {
    const char* key;
    const char* label;
    bool  isColor;
    Color colorDef;
    float numDef, numMin, numMax, numStep;
} kDefs[] = {
    {"color.bg_top",        "Fondo sup.",     true,  {20,20,28,255},    0,0,0,0},
    {"color.bg_bottom",     "Fondo inf.",     true,  {26,26,38,255},    0,0,0,0},
    {"color.accent",        "Acento",         true,  {90,200,170,255},  0,0,0,0},
    {"color.text",          "Texto",          true,  {237,237,239,255}, 0,0,0,0},
    {"color.text_dim",      "Texto tenue",    true,  {122,122,142,255}, 0,0,0,0},
    {"color.progress",      "Progreso",       true,  {90,200,170,255},  0,0,0,0},
    {"color.panel",         "Panel",          true,  {17,17,32,255},    0,0,0,0},
    {"color.separator",     "Separador",      true,  {37,37,58,255},    0,0,0,0},
    {"color.row_active",    "Fila activa",    true,  {21,32,48,255},    0,0,0,0},
    {"color.button",        "Boton",          true,  {32,32,54,255},    0,0,0,0},
    {"color.cover_fill",    "Borde caratula", true,  {0,0,0,255},       0,0,0,0},
    {"color.cover_outline", "Contorno carat.",true,  {77,73,73,255},    0,0,0,0},
    {"layout.cover_size",    "Tam.caratula",  false, {0,0,0,0}, 180.f, 48.f, 192.f, 4.f},
    {"layout.cover_radius",  "Radio esq.",    false, {0,0,0,0},   8.f,  0.f,  24.f, 1.f},
    {"layout.cover_border",  "Grosor borde",  false, {0,0,0,0},   4.f,  0.f,  16.f, 1.f},
    {"layout.cover_outline", "Grosor contorno",false,{0,0,0,0},   1.5f, 0.f,   8.f, 0.5f},
    // Los ajustes de comportamiento (show_filename, resume_on_headphone,
    // save_playback_pos) viven SOLO en la pestaña Ajustes. teSave los preserva.
};
static const int kN = (int)(sizeof(kDefs) / sizeof(kDefs[0]));

// ---------------------------------------------------------------------------
// teInit / teSave
// ---------------------------------------------------------------------------
void teInit(ThemeEditorState& st, const Theme& theme) {
    st.params.clear();
    for (int i = 0; i < kN; ++i) {
        TeParam p{};
        p.key      = kDefs[i].key;
        p.label    = kDefs[i].label;
        p.isColor  = kDefs[i].isColor;
        p.colorDef = kDefs[i].colorDef;
        p.numDef   = kDefs[i].numDef;
        p.numMin   = kDefs[i].numMin;
        p.numMax   = kDefs[i].numMax;
        p.numStep  = kDefs[i].numStep;
        if (p.isColor)
            p.colorVal = theme.getColor(p.key, p.colorDef);
        else
            p.numVal = theme.getFloat(p.key, p.numDef);
        st.params.push_back(p);
    }
    st.sel = 0; st.scroll = 0; st.comp = 0; st.modified = false;
    st.scrollF = 0.f; st.touchMoved = false;
}

bool teSave(const ThemeEditorState& st) {
    static const char* kPath = "sdmc:/3ds/MonPlayer3ds/themes/default/theme.cfg";

    // Preservar las lineas settings.* existentes: el editor ya no las edita,
    // pero al reescribir el archivo no debemos borrarlas (las gestiona Ajustes).
    std::vector<std::string> settingsLines;
    {
        FILE* fr = fopen(kPath, "r");
        if (fr) {
            char line[256];
            while (fgets(line, sizeof(line), fr)) {
                if (strncmp(line, "settings.", 9) == 0) {
                    size_t n = strlen(line);
                    while (n > 0 && (line[n-1]=='\n'||line[n-1]=='\r')) line[--n]='\0';
                    settingsLines.push_back(line);
                }
            }
            fclose(fr);
        }
    }

    mkdir("sdmc:/3ds",                                  0777);
    mkdir("sdmc:/3ds/MonPlayer3ds",                     0777);
    mkdir("sdmc:/3ds/MonPlayer3ds/themes",              0777);
    mkdir("sdmc:/3ds/MonPlayer3ds/themes/default",      0777);
    std::ofstream f(kPath);
    if (!f.is_open()) return false;
    f << "# MonPlayer3DS v2 theme\n\n";
    for (const auto& p : st.params) {
        if (p.isColor) {
            char hex[12];
            snprintf(hex, sizeof(hex), "#%02X%02X%02X",
                     (int)p.colorVal.r, (int)p.colorVal.g, (int)p.colorVal.b);
            f << p.key << " = " << hex << "\n";
        } else {
            char val[16];
            snprintf(val, sizeof(val), "%g", p.numVal);  // %g preserva decimales
            f << p.key << " = " << val << "\n";
        }
    }
    // Re-escribir las settings preservadas
    for (const auto& s : settingsLines) f << s << "\n";
    return true;
}

// ---------------------------------------------------------------------------
// teUpdate — procesa input del editor de tema
// ---------------------------------------------------------------------------
static int s_repTimer  = 0;
static u32 s_lastHeld  = 0;
static int s_touchZone = 0;
static int s_touchComp = 0;

static const float kLY0  = 17.f;
static const float kRowH = 20.f;
static const int   kVIS  = 7;
static const float kEdY  = kLY0 + kVIS * kRowH + 5.f;

static void applyColorSlider(ThemeEditorState& st, int comp, int tx) {
    if (st.sel < 0 || st.sel >= (int)st.params.size()) return;
    TeParam& p = st.params[st.sel];
    if (!p.isColor) return;
    float frac = (float)(tx - 40) / 236.f;
    if (frac < 0.f) frac = 0.f;
    if (frac > 1.f) frac = 1.f;
    uint8_t* cp = (comp==0) ? &p.colorVal.r : (comp==1) ? &p.colorVal.g : &p.colorVal.b;
    *cp = (uint8_t)(frac * 255.f + 0.5f);
    st.modified = true;
}

static void applyNumSlider(ThemeEditorState& st, int tx) {
    if (st.sel < 0 || st.sel >= (int)st.params.size()) return;
    TeParam& p = st.params[st.sel];
    if (p.isColor) return;
    float frac = (float)(tx - 100) / 210.f;
    if (frac < 0.f) frac = 0.f;
    if (frac > 1.f) frac = 1.f;
    p.numVal = p.numMin + frac * (p.numMax - p.numMin);
    if (p.numVal < p.numMin) p.numVal = p.numMin;
    if (p.numVal > p.numMax) p.numVal = p.numMax;
    st.modified = true;
}

bool teUpdate(ThemeEditorState& st, u32 kDown, u32 kHeld, bool& outSaved) {
    outSaved = false;
    const int n = (int)st.params.size();

    if (kHeld == s_lastHeld) ++s_repTimer; else s_repTimer = 0;
    s_lastHeld = kHeld;
    const bool rep   = (s_repTimer > 18) && (s_repTimer % 4 == 0);
    const bool left  = (kDown & KEY_LEFT)  || ((kHeld & KEY_LEFT)  && rep);
    const bool right = (kDown & KEY_RIGHT) || ((kHeld & KEY_RIGHT) && rep);
    const bool up    = (kDown & KEY_UP)    || ((kHeld & KEY_UP)    && rep);
    const bool down  = (kDown & KEY_DOWN)  || ((kHeld & KEY_DOWN)  && rep);
    const bool fast  = (kHeld & KEY_R) != 0;

    if (up) {
        if (st.sel > 0) { --st.sel; st.comp = 0; }
        if (st.sel < st.scroll) st.scroll = st.sel;
        st.scrollF = (float)st.scroll;   // sincronizar scroll tactil
    }
    if (down) {
        if (st.sel < n - 1) { ++st.sel; st.comp = 0; }
        if (st.sel >= st.scroll + kVIS) st.scroll = st.sel - kVIS + 1;
        st.scrollF = (float)st.scroll;
    }

    TeParam& cur = st.params[st.sel];
    if (cur.isColor) {
        if (kDown & KEY_L) st.comp = (st.comp + 2) % 3;
        if (kDown & KEY_R) st.comp = (st.comp + 1) % 3;
        uint8_t* cp = (st.comp==0) ? &cur.colorVal.r :
                      (st.comp==1) ? &cur.colorVal.g : &cur.colorVal.b;
        int d = fast ? 8 : 1;
        if (left)  { int v=(int)*cp-d; *cp=(uint8_t)(v<0?0:v);    st.modified=true; }
        if (right) { int v=(int)*cp+d; *cp=(uint8_t)(v>255?255:v); st.modified=true; }
    } else {
        float step = cur.numStep * (fast ? 4.f : 1.f);
        if (left)  { cur.numVal = fmaxf(cur.numMin, cur.numVal-step); st.modified=true; }
        if (right) { cur.numVal = fminf(cur.numMax, cur.numVal+step); st.modified=true; }
    }

    if (kDown & KEY_Y) {
        if (cur.isColor) cur.colorVal = cur.colorDef;
        else             cur.numVal   = cur.numDef;
        st.modified = true;
    }

    touchPosition touch;
    hidTouchRead(&touch);
    const int tx = (int)touch.px, ty = (int)touch.py;
    const bool touchDown = (kHeld & KEY_TOUCH) != 0;
    const bool hasTouch  = (touch.px != 0 || touch.py != 0);

    static bool s_wasTouching = false;

    if (kDown & KEY_TOUCH) {
        s_touchZone = 0;
        st.touchMoved  = false;
        st.touchStartY = (float)ty;
        st.touchLastY  = (float)ty;
        // Zona de lista: pendiente de tap (seleccionar) o drag (scroll).
        if (ty >= (int)kLY0 && ty < (int)(kLY0 + kVIS * kRowH)) {
            s_touchZone = 1;
        }
        // Sliders: actuan al instante (igual que antes).
        if (st.params[st.sel].isColor) {
            for (int c = 0; c < 3; ++c) {
                int sy = (int)(kEdY + c * 14.f);
                if (tx >= 36 && tx <= 280 && ty >= sy-3 && ty <= sy+11) {
                    st.comp = c; s_touchComp = c; s_touchZone = 2;
                    applyColorSlider(st, c, tx); break;
                }
            }
        } else {
            int sy = (int)(kEdY + 12.f);
            if (tx >= 96 && tx <= 314 && ty >= sy-4 && ty <= sy+12) {
                s_touchZone = 3; applyNumSlider(st, tx);
            }
        }
    }
    else if (touchDown && hasTouch) {
        // Arrastre (solo con coordenadas reales; los frames de gracia dan 0,0).
        if (s_touchZone == 1) {
            float dy = (float)ty - st.touchLastY;
            st.touchLastY = (float)ty;
            if (fabsf((float)ty - st.touchStartY) > 6.f) st.touchMoved = true;
            if (st.touchMoved) st.scrollF -= dy / kRowH;
        } else if (s_touchZone == 2 && st.params[st.sel].isColor) {
            applyColorSlider(st, s_touchComp, tx);
        } else if (s_touchZone == 3 && !st.params[st.sel].isColor) {
            applyNumSlider(st, tx);
        }
    }

    // Soltar: un tap (sin arrastre) en la lista selecciona la fila tocada.
    if (s_wasTouching && !touchDown) {
        if (s_touchZone == 1 && !st.touchMoved) {
            int row = (int)((st.touchStartY - kLY0) / kRowH);
            int idx = st.scroll + row;
            if (idx >= 0 && idx < n) { st.sel = idx; st.comp = 0; }
        }
        s_touchZone = 0;
    }
    s_wasTouching = touchDown;

    // Clamp del scroll tactil y sincronizar el indice entero.
    {
        float maxScroll = (float)((n > kVIS) ? (n - kVIS) : 0);
        if (st.scrollF < 0.f) st.scrollF = 0.f;
        if (st.scrollF > maxScroll) st.scrollF = maxScroll;
        st.scroll = (int)(st.scrollF + 0.5f);
    }

    if (kDown & KEY_START) { teSave(st); outSaved = true; return false; }
    if (kDown & KEY_B)     { return false; }
    return true;
}

// ---------------------------------------------------------------------------
// Helpers de dibujo internos
// ---------------------------------------------------------------------------
static Color teGetC(const ThemeEditorState& st, const char* key, Color def) {
    for (const auto& p : st.params)
        if (p.isColor && strcmp(p.key, key) == 0) return p.colorVal;
    return def;
}

static float teGetF(const ThemeEditorState& st, const char* key, float def) {
    for (const auto& p : st.params)
        if (!p.isColor && strcmp(p.key, key) == 0) return p.numVal;
    return def;
}

static void teTxt(C2D_TextBuf buf, const char* s, float x, float y,
                  float z, float sc, u32 col) {
    C2D_Text t; C2D_TextBufClear(buf);
    C2D_TextParse(&t, buf, s); C2D_TextOptimize(&t);
    C2D_DrawText(&t, C2D_WithColor, uiSnapCoord(x), uiSnapCoord(y), z, sc, sc, col);
}

static void teTxtR(C2D_TextBuf buf, const char* s, float rx, float y,
                   float z, float sc, u32 col) {
    C2D_Text t; C2D_TextBufClear(buf);
    C2D_TextParse(&t, buf, s); C2D_TextOptimize(&t);
    float w=0.f,h=0.f; C2D_TextGetDimensions(&t,sc,sc,&w,&h);
    C2D_DrawText(&t, C2D_WithColor, uiSnapCoord(rx-w), uiSnapCoord(y), z, sc, sc, col);
}

static void teSlider(float x, float y, float z, float w, float h,
                     float frac, u32 trackCol, u32 fillCol, bool active, u32 actBorder) {
    if (active)
        uiDrawRoundRect(x-1.f, y-1.f, z-0.01f, w+2.f, h+2.f, (h+2.f)*0.5f, actBorder, 0);
    uiDrawRoundRect(x, y, z, w, h, h*0.5f, trackCol, 0);
    float fw = fmaxf(0.f, frac * (w - 2.f));
    if (fw > 0.5f)
        uiDrawRoundRect(x+1.f, y+1.f, z+0.01f, fw, h-2.f, (h-2.f)*0.5f, fillCol, 0);
    C2D_DrawCircleSolid(x+1.f+fw, y+h*0.5f, z+0.02f, h*0.6f,
                        active ? 0xFFFFFFFF : 0xFFAAAAAA);
}

// ---------------------------------------------------------------------------
// teDrawTop — pantalla superior del editor de tema (400x240)
// ---------------------------------------------------------------------------
void teDrawTop(C2D_TextBuf buf, const ThemeEditorState& st) {
    Color bgTop  = teGetC(st, "color.bg_top",    {20,20,28,255});
    Color accent = teGetC(st, "color.accent",    {90,200,170,255});
    Color txt    = teGetC(st, "color.text",      {237,237,239,255});
    Color dim    = teGetC(st, "color.text_dim",  {122,122,142,255});
    Color panel  = teGetC(st, "color.panel",     {17,17,32,255});
    Color sep    = teGetC(st, "color.separator", {37,37,58,255});

    C2D_DrawRectSolid(0, 0, 0.1f, 400.f, 240.f, bgTop.abgr());
    C2D_DrawRectSolid(0, 0, 0.2f, 400.f, 16.f, panel.abgr());
    teTxt(buf, "Tema", 6.f, 2.f, 0.3f, 0.42f, accent.abgr());

    const float swY0=18.f, rowH=18.f, swS=11.f;   // rowH 18: caben 12 colores
    int ci = 0;
    for (int i = 0; i < (int)st.params.size(); ++i) {
        if (!st.params[i].isColor) continue;
        float ry = swY0 + ci * rowH;
        bool sel = (i == st.sel);
        if (sel) uiDrawRoundRect(2.f, ry, 0.25f, 195.f, rowH-1.f, 3.f, 0xFF282836, 0);
        uiDrawRoundRect(4.f, ry+(rowH-swS)*0.5f, 0.4f, swS, swS, 3.f,
                        st.params[i].colorVal.abgr(), 0);
        u32 lc = sel ? accent.abgr() : txt.abgr();
        teTxt(buf, st.params[i].label, 18.f, ry+3.f, 0.5f, 0.36f, lc);
        char hex[10];
        snprintf(hex,sizeof(hex),"#%02X%02X%02X",
                 (int)st.params[i].colorVal.r,
                 (int)st.params[i].colorVal.g,
                 (int)st.params[i].colorVal.b);
        teTxtR(buf, hex, 196.f, ry+11.f, 0.5f, 0.30f, dim.abgr());
        ++ci;
    }

    C2D_DrawRectSolid(197.f, 16.f, 0.3f, 1.f, 224.f, sep.abgr());

    const TeParam& cur = st.params[st.sel];
    const float rx=204.f; float ry2=22.f;
    teTxt(buf, cur.label, rx, ry2, 0.5f, 0.46f, accent.abgr()); ry2 += 20.f;

    if (cur.isColor) {
        uiDrawRoundRect(rx, ry2, 0.5f, 56.f, 56.f, 8.f, cur.colorVal.abgr(), 0);
        char hex[12];
        snprintf(hex,sizeof(hex),"#%02X%02X%02X",
                 (int)cur.colorVal.r,(int)cur.colorVal.g,(int)cur.colorVal.b);
        teTxt(buf, hex, rx+62.f, ry2+4.f, 0.5f, 0.46f, txt.abgr());
        teTxt(buf, "Default:", rx+62.f, ry2+24.f, 0.5f, 0.36f, dim.abgr());
        char hexd[12];
        snprintf(hexd,sizeof(hexd),"#%02X%02X%02X",
                 (int)cur.colorDef.r,(int)cur.colorDef.g,(int)cur.colorDef.b);
        teTxt(buf, hexd, rx+62.f, ry2+36.f, 0.5f, 0.34f, dim.abgr());
        uiDrawRoundRect(rx+142.f, ry2+24.f, 0.5f, 14.f, 14.f, 3.f, cur.colorDef.abgr(), 0);
        ry2 += 64.f;

        static const char* cNames[3] = {"R","G","B"};
        static const u32   cFill[3]  = {0xFF0000FF,0xFF00FF00,0xFFFF0000};
        const uint8_t cVals[3] = {cur.colorVal.r, cur.colorVal.g, cur.colorVal.b};
        const float slW=174.f, slH=10.f, slGap=18.f;
        for (int c=0;c<3;++c) {
            bool act=(st.comp==c);
            u32 lc=act?accent.abgr():dim.abgr();
            teTxt(buf,cNames[c],rx,ry2+1.f,0.5f,0.40f,lc);
            char vStr[6]; snprintf(vStr,sizeof(vStr),"%3d",(int)cVals[c]);
            teTxtR(buf,vStr,rx+20.f+slW,ry2+1.f,0.5f,0.38f,lc);
            teSlider(rx+14.f,ry2,0.5f,slW,slH,cVals[c]/255.f,0xFF303040,cFill[c],act,accent.abgr());
            ry2+=slGap;
        }
    } else {
        char vStr[16]; snprintf(vStr,sizeof(vStr),"%g",cur.numVal);
        teTxt(buf,vStr,rx+10.f,ry2,0.5f,0.80f,txt.abgr()); ry2+=42.f;
        char rStr[64];
        snprintf(rStr,sizeof(rStr),"Min: %g   Max: %g   Default: %g",
                 cur.numMin,cur.numMax,cur.numDef);
        teTxt(buf,rStr,rx,ry2,0.5f,0.37f,dim.abgr()); ry2+=18.f;
        float frac=(cur.numVal-cur.numMin)/(cur.numMax-cur.numMin+0.001f);
        teSlider(rx,ry2,0.5f,190.f,12.f,frac,0xFF303040,accent.abgr(),false,0);
    }

    // -----------------------------------------------------------------------
    // Vista previa de la caratula con la configuracion actual (en vivo).
    // Miniatura escalada: muestra tamaño/radio/grosores/colores reales.
    // -----------------------------------------------------------------------
    {
        float csize = teGetF(st, "layout.cover_size",    180.f);
        float crad  = teGetF(st, "layout.cover_radius",    8.f);
        float cbord = teGetF(st, "layout.cover_border",    4.f);
        float coutl = teGetF(st, "layout.cover_outline",  1.5f);
        Color cfill = teGetC(st, "color.cover_fill",    {0,0,0,255});
        Color coutc = teGetC(st, "color.cover_outline", {77,73,73,255});

        const float prevMax = 52.f;   // lado maximo de la miniatura
        float scale = (csize > 1.f) ? prevMax / csize : 1.f;
        float ps = csize * scale;
        float pr = crad  * scale;
        float pb = cbord * scale;
        float po = coutl * scale;
        // Zona inferior derecha de la pantalla superior del editor.
        float px = 396.f - ps - 6.f;
        float py = 220.f - ps;

        teTxtR(buf, "Vista previa", px + ps, py - 12.f, 0.5f, 0.34f, dim.abgr());
        LoadedImage emptyImg;   // ok=false → uiDrawGridTile dibuja el relleno
        // Centro gris (simula la foto) para apreciar el grosor del marco/contorno.
        uiDrawGridTile(emptyImg, px, py, 0.5f, ps, pr,
                       0xFF707070, pb, po, cfill.abgr(), coutc.abgr());
    }

    teTxtR(buf,"L/R: componente  R(hold): rapido",396.f,228.f,0.3f,0.31f,dim.abgr());
}

// ---------------------------------------------------------------------------
// teDrawBot — pantalla inferior del editor de tema (320x240)
// ---------------------------------------------------------------------------
void teDrawBot(C2D_TextBuf buf, const ThemeEditorState& st) {
    Color bgBot  = teGetC(st,"color.bg_bottom",{26,26,38,255});
    Color accent = teGetC(st,"color.accent",   {90,200,170,255});
    Color txt    = teGetC(st,"color.text",     {237,237,239,255});
    Color dim    = teGetC(st,"color.text_dim", {122,122,142,255});
    Color panel  = teGetC(st,"color.panel",    {17,17,32,255});
    Color sep    = teGetC(st,"color.separator",{37,37,58,255});

    C2D_DrawRectSolid(0,0,0.1f,320.f,240.f,bgBot.abgr());
    C2D_DrawRectSolid(0,0,0.2f,320.f,16.f,panel.abgr());
    teTxt(buf,"Configuracion del tema",6.f,2.f,0.3f,0.40f,accent.abgr());
    if (st.modified) teTxtR(buf,"*",314.f,2.f,0.3f,0.44f,accent.abgr());

    const float swS=12.f;
    for (int i=0;i<kVIS;++i) {
        int idx=st.scroll+i;
        if (idx>=(int)st.params.size()) break;
        const TeParam& p=st.params[idx];
        float ry=kLY0+i*kRowH;
        bool sel=(idx==st.sel);
        if (sel) uiDrawRoundRect(2.f,ry,0.3f,316.f,kRowH-1.f,3.f,0xFF282836,0);
        if (p.isColor)
            uiDrawRoundRect(4.f,ry+(kRowH-swS)*0.5f,0.4f,swS,swS,3.f,p.colorVal.abgr(),0);
        float lx=p.isColor?20.f:4.f;
        u32 lc=sel?accent.abgr():txt.abgr();
        teTxt(buf,p.label,lx,ry+4.f,0.5f,0.40f,lc);
        char val[14];
        if (p.isColor)
            snprintf(val,sizeof(val),"#%02X%02X%02X",
                     (int)p.colorVal.r,(int)p.colorVal.g,(int)p.colorVal.b);
        else
            snprintf(val,sizeof(val),"%.0f",p.numVal);
        teTxtR(buf,val,315.f,ry+5.f,0.5f,0.37f,sel?accent.abgr():dim.abgr());
    }

    if ((int)st.params.size()>kVIS) {
        float sbH=kVIS*kRowH;
        float thumbH=fmaxf(12.f,sbH*kVIS/(float)st.params.size());
        float tmax=(float)(st.params.size()-kVIS);
        float t=(tmax>0.f)?(float)st.scroll/tmax:0.f;
        float thumbY=kLY0+t*(sbH-thumbH);
        C2D_DrawRectSolid(315.f,kLY0,0.4f,4.f,sbH,sep.abgr());
        uiDrawRoundRect(315.f,thumbY,0.5f,4.f,thumbH,2.f,accent.abgr(),0);
    }

    C2D_DrawRectSolid(0.f,kLY0+kVIS*kRowH,0.4f,320.f,1.f,sep.abgr());

    const TeParam& cur=st.params[st.sel];
    if (cur.isColor) {
        static const char* cNames[3]={"R","G","B"};
        static const u32   cFill[3]={0xFF0000FF,0xFF00FF00,0xFFFF0000};
        const uint8_t cVals[3]={cur.colorVal.r,cur.colorVal.g,cur.colorVal.b};
        const float slW=236.f,slH=8.f;
        for (int c=0;c<3;++c) {
            float cy=kEdY+c*14.f;
            bool act=(st.comp==c);
            u32 lc=act?accent.abgr():dim.abgr();
            teTxt(buf,cNames[c],4.f,cy+0.5f,0.5f,0.38f,lc);
            char vs[6]; snprintf(vs,sizeof(vs),"%3d",(int)cVals[c]);
            teTxt(buf,vs,14.f,cy+0.5f,0.5f,0.38f,lc);
            teSlider(40.f,cy,0.5f,slW,slH,cVals[c]/255.f,0xFF303040,cFill[c],act,accent.abgr());
        }
    } else {
        char val[16]; snprintf(val,sizeof(val),"%g",cur.numVal);
        teTxt(buf,"<",14.f,kEdY+10.f,0.5f,0.50f,dim.abgr());
        teTxt(buf,val,38.f,kEdY+7.f,0.5f,0.62f,txt.abgr());
        teTxt(buf,">",82.f,kEdY+10.f,0.5f,0.50f,dim.abgr());
        float frac=(cur.numVal-cur.numMin)/(cur.numMax-cur.numMin+0.001f);
        teSlider(100.f,kEdY+12.f,0.5f,210.f,8.f,frac,0xFF303040,accent.abgr(),false,0);
        char rStr[40]; snprintf(rStr,sizeof(rStr),"%g - %g",cur.numMin,cur.numMax);
        teTxtR(buf,rStr,314.f,kEdY+28.f,0.5f,0.34f,dim.abgr());
    }

    C2D_DrawRectSolid(0.f,222.f,0.2f,320.f,18.f,panel.abgr());
    teTxt(buf,"Arr/Ab:navegar  Izq/Der:editar  L/R:comp  Y:reset  B:salir  START:guardar",
          4.f,224.f,0.3f,0.31f,dim.abgr());
}
