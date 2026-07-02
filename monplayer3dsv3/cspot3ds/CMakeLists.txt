# Wrapper para compilar cspot + bell como librerias estaticas para 3DS.
# Se compila con el toolchain de devkitPro:
#   cmake -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/3DS.cmake ...
cmake_minimum_required(VERSION 3.13)
project(cspot3ds C CXX)

# bell elige su backend de plataforma con "UNIX AND NOT APPLE"; devkitARM
# provee pthread/semaphores POSIX via newlib+libctru, asi que la rama
# linux/ compila tal cual en 3DS.
set(UNIX TRUE)

# Flags de socket que faltan en libctru:
#  - AI_ALL: getaddrinfo de libctru ignora los flags extra; 0 es inocuo.
#  - FIONREAD: el ioctl de SOC solo soporta FIONBIO(=1). Se define para que
#    TCPSocket::poll() compile; nadie lo llama (verificado con grep).
#  - SO_RCVTIMEO/SO_SNDTIMEO: SOC no soporta timeouts de socket; con los
#    valores BSD estandar el setsockopt devuelve error y el codigo lo ignora.
#    ponytail: sin timeout de socket un recv puede colgarse si el servidor
#    se cae; si pasa en la practica, envolver recv con select().
add_compile_definitions(AI_ALL=0 FIONREAD=2 SO_RCVTIMEO=0x1006 SO_SNDTIMEO=0x1005)

# ntohl/htonl viven en arpa/inet.h en libctru (en glibc los trae netinet/in.h).
add_compile_options(-include arpa/inet.h)

# cspot decodifica Vorbis el mismo (TrackPlayer + tremor via ov_callbacks);
# no usa la capa audio-codec/containers/dsp de bell. Tremor se compila
# igualmente porque bell lo anade fuera del condicional de codecs.
set(BELL_DISABLE_CODECS ON CACHE BOOL "" FORCE)
set(BELL_DISABLE_SINKS ON CACHE BOOL "" FORCE)   # el sink es nuestro AudioEngine
set(BELL_DISABLE_MQTT ON CACHE BOOL "" FORCE)
set(BELL_DISABLE_WEBSERVER ON CACHE BOOL "" FORCE)  # civetweb necesita sys/poll.h

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../cspot/cspot cspot)

# Fuera del build (cspot core no los usa; el zeroconf tendra implementacion
# propia para 3DS mas adelante):
#  - MDNSService (linux): usa getifaddrs, que libctru no tiene.
#  - mdnssvc/civetweb: necesitan net/if.h, IPv6 y sys/poll.h.
get_target_property(BELL_SRC bell SOURCES)
list(FILTER BELL_SRC EXCLUDE REGEX "MDNSService|mdnssvc|civetweb|BellHTTPServer|MGStreamAdapter")
set_target_properties(bell PROPERTIES SOURCES "${BELL_SRC}")
