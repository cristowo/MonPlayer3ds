#pragma once
#include <mutex>
// Instala un logger bell que duplica todo a sdmc:/monplayer3ds3_log.txt.
void installFileLogger();
// Mutex que serializa los printf del logger. Tomarlo mientras se dibuja en
// la consola inferior evita que un log de otro hilo caiga a mitad de dibujo.
std::mutex& loggerMutex();
