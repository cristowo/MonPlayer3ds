#------------------------------------------------------------------------
# Makefile — MonPlayer3DS v3 (devkitARM / devkitPro)
# Paso 1: solo consola + SOC + mbedtls. La UI/audio de v2 se sumara luego.
#------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Define DEVKITARM. Ej: export DEVKITARM=$$DEVKITPRO/devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := MonPlayer3ds3
BUILD       := build
SOURCES     := source
INCLUDES    := include

export APP_TITLE       := MonPlayer3DS 3
export APP_DESCRIPTION := Reproductor de musica v3
export APP_AUTHOR      := crip

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -Wall -O2 -mword-relocations -ffunction-sections \
            $(ARCH) $(INCLUDE) -D__3DS__
CXXFLAGS := $(CFLAGS) -fno-rtti -std=gnu++17 -Wno-psabi
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

CSPOT   := $(TOPDIR)/cspot/cspot
LIBS    := -lcspot -lbell -lmbedtls -lmbedx509 -lmbedcrypto -lctru -lm
LIBDIRS := $(CTRULIB) $(PORTLIBS)

# Librerias estaticas de cspot/bell (compiladas aparte con cmake, ver
# cspot3ds/CMakeLists.txt) y sus cabeceras.
CSPOT_INCLUDES := -I$(CSPOT)/include \
                  -I$(CSPOT)/bell/main/utilities/include \
                  -I$(CSPOT)/bell/main/io/include \
                  -I$(CSPOT)/bell/main/audio-dsp/include \
                  -I$(CSPOT)/bell/main/platform \
                  -I$(CSPOT)/bell/external/nanopb \
                  -I$(CSPOT)/bell/external/nlohmann_json/include \
                  -I$(CSPOT)/bell/external/fmt/include \
                  -I$(CSPOT)/bell/external/tremor \
                  -I$(TOPDIR)/build-cspot/cspot
CSPOT_LIBPATHS := -L$(TOPDIR)/build-cspot/cspot -L$(TOPDIR)/build-cspot/cspot/bell

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))

export LD      := $(CXX)
export OFILES  := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  $(CSPOT_INCLUDES) \
                  -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(CSPOT_LIBPATHS) $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

.PHONY: $(BUILD) clean all

all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).elf

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).3dsx: $(OUTPUT).elf $(OUTPUT).smdh
$(OUTPUT).elf:  $(OFILES)

-include $(DEPENDS)

endif
