#---------------------------------------------------------------------------------
# Makefile para MonPlayer3ds (devkitARM / devkitPro)
# Requiere: devkitPro instalado, variable DEVKITPRO definida.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Define DEVKITARM en tu entorno. Ej: export DEVKITARM=$$DEVKITPRO/devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

#---------------------------------------------------------------------------------
TARGET      := MonPlayer3ds
BUILD       := build
SOURCES     := source
INCLUDES    := include
export APP_TITLE       := MonPlayer3ds
export APP_DESCRIPTION := Reproductor de musica con temas
export APP_AUTHOR      := crip
ICON                   := icon.png

#---------------------------------------------------------------------------------
ARCH    := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS  := -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH) \
           $(INCLUDE) -D__3DS__
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17
ASFLAGS := -g $(ARCH)
LDFLAGS = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

# Librerias base: siempre requeridas
LIBS    := -lcitro2d -lcitro3d -lmpg123
LIBDIRS := $(CTRULIB) $(PORTLIBS)

# Decoders opcionales: se agregan automaticamente si las librerias estan instaladas.
# Para instalarlas: dkp-pacman -S 3ds-libvorbisidec 3ds-opusfile 3ds-flac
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

LIBS    += -lpng -ljpeg -lz -lctru -lm

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

ifeq ($(strip $(CPPFILES)),)
    export LD := $(CC)
else
    export LD := $(CXX)
endif

export OFILES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

# SMDH (icono + nombre en el home menu)
# Usa icon.png si existe, si no cae al icono por defecto de devkitpro
ifneq ($(wildcard $(TOPDIR)/$(ICON)),)
    export APP_ICON := $(TOPDIR)/$(ICON)
else
    export APP_ICON := $(CTRULIB)/default_icon.png
endif

export _3DSXDEPS := $(OUTPUT).smdh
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
