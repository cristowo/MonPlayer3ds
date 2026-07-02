#include "file_logger.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>

#include <BellLogger.h>

// Logger dual: pantalla + sdmc:/monplayer3ds3_log.txt. La consola de la 3DS
// pierde las lineas con el scroll; el archivo conserva todo para diagnostico.
namespace {
std::mutex gLogMu;  // compartido con drawButtons via loggerMutex()

class DualLogger : public bell::AbstractLogger {
 public:
  DualLogger() { file_ = fopen("sdmc:/monplayer3ds3_log.txt", "w"); }

  void log(char level, const std::string& fn, int line, const char* fmt,
           va_list args) {
    std::scoped_lock lk(gLogMu);
    // nombre de archivo sin ruta
    size_t slash = fn.find_last_of("/\\");
    const char* base = fn.c_str() + (slash == std::string::npos ? 0 : slash + 1);

    char msg[512];
    vsnprintf(msg, sizeof(msg), fmt, args);

    printf("%c %s:%d: %s\n", level, base, line, msg);
    if (file_) {
      fprintf(file_, "%c %s:%d: %s\n", level, base, line, msg);
      // fflush por linea bloqueaba la SD en los cambios de pista. El spam
      // es nivel D (Mercury); I y E se persisten para el forense post-crash.
      if (level != 'D') fflush(file_);
    }
  }

#define IMPL(name, ch)                                                     \
  void name(std::string filename, int line, std::string, const char* fmt, \
            ...) override {                                                \
    va_list args;                                                          \
    va_start(args, fmt);                                                   \
    log(ch, filename, line, fmt, args);                                    \
    va_end(args);                                                          \
  }
  IMPL(debug, 'D')
  IMPL(info, 'I')
  IMPL(error, 'E')
#undef IMPL

 private:
  FILE* file_ = nullptr;
};

}  // namespace

void installFileLogger() {
  bell::bellGlobalLogger = new DualLogger();
}

std::mutex& loggerMutex() {
  return gLogMu;
}
