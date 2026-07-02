#include "file_logger.h"

#include <cstdarg>
#include <cstdio>
#include <mutex>

#include <BellLogger.h>

// Logger dual: pantalla + sdmc:/monplayer3ds3_log.txt. La consola de la 3DS
// pierde las lineas con el scroll; el archivo conserva todo para diagnostico.
namespace {

class DualLogger : public bell::AbstractLogger {
 public:
  DualLogger() { file_ = fopen("sdmc:/monplayer3ds3_log.txt", "w"); }

  void log(char level, const std::string& fn, int line, const char* fmt,
           va_list args) {
    std::scoped_lock lk(mu_);
    // nombre de archivo sin ruta
    size_t slash = fn.find_last_of("/\\");
    const char* base = fn.c_str() + (slash == std::string::npos ? 0 : slash + 1);

    char msg[512];
    vsnprintf(msg, sizeof(msg), fmt, args);

    printf("%c %s:%d: %s\n", level, base, line, msg);
    if (file_) {
      fprintf(file_, "%c %s:%d: %s\n", level, base, line, msg);
      fflush(file_);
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
  std::mutex mu_;
};

}  // namespace

void installFileLogger() {
  bell::bellGlobalLogger = new DualLogger();
}
