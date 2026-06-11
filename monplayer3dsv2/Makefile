#------------------------------------------------------------------------
# Makefile — MonPlayer3DS v2 (devkitARM / devkitPro)
#
# Todos los .cpp viven en source/ (nuevos + copias de v1).
# No se usan VPATH ni rutas relativas al proyecto padre.
#------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Define DEVKITARM. Ej: export DEVKITARM=$$DEVKITPRO/devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := MonPlayer3ds2
BUILD       := build
SOURCES     := source
INCLUDES    := include

export APP_TITLE       := MonPlayer3DS 2
export APP_DESCRIPTION := Reproductor de musica v2
export APP_AUTHOR      := crip
ICON        := icon.png

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS   := -g -Wall -O2 -mword-relocations -ffunction-sections \
            $(ARCH) $(INCLUDE) -D__3DS__
# -Wno-psabi: silencia las "notes" de GCC sobre el cambio de ABI de ARM en
# GCC 7.1 (parameter passing for argument...). Solo afectarian al enlazar
# con codigo compilado con GCC <7.1, cosa que aqui no ocurre.
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17 -Wno-psabi
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS    := -lcitro2d -lcitro3d -lmpg123
LIBDIRS := $(CTRULIB) $(PORTLIBS)

_PI := $(PORTLIBS)/include
ifneq ($(wildcard $(_PI)/tremor/ivorbisfile.h),)
LIBS += -lvorbisidec
endif
ifneq ($(wildcard $(_PI)/ogg/ogg.h),)
LIBS += -logg
endif
ifneq ($(wildcard $(_PI)/opusfile.h),)
LIBS += -lopusfile -lopus
endif
ifneq ($(wildcard $(_PI)/FLAC/stream_decoder.h),)
LIBS += -lFLAC
endif
LIBS += -lpng -ljpeg -lz -lctru -lm

ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))

ifeq ($(strip $(CPPFILES)),)
    export LD := $(CC)
else
    export LD := $(CXX)
endif

export OFILES   := $(CPPFILES:.cpp=.o)
export INCLUDE  := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                   -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

ifneq ($(wildcard $(TOPDIR)/$(ICON)),)
    export APP_ICON := $(TOPDIR)/$(ICON)
else
    export APP_ICON := $(CTRULIB)/default_icon.png
endif

export _3DSXDEPS  := $(OUTPUT).smdh
export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh

.PHONY: $(BUILD) clean all
all: $(BUILD)
$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).elf $(TARGET).smdh
else
DEPENDS := $(OFILES:.o=.d)
$(OUTPUT).3dsx : $(OUTPUT).elf $(OUTPUT).smdh
$(OUTPUT).elf  : $(OFILES)
-include $(DEPENDS)
endif
