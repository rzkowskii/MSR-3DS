#---------------------------------------------------------------------------------
.SUFFIXES:
.DELETE_ON_ERROR:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

# This 3DSX deliberately carries no MSR game content. It is a clean-room engine
# and format loader; the user supplies a locally generated pack on the SD card.
ifeq ($(HW),1)
TARGET      := msr3ds-hw
BUILD       := build-hw
else
TARGET      := msr3ds
BUILD       := build-loader
endif
# IMAGE=1 builds an ELF for an unencrypted homebrew CCI with assets in RomFS.
# Keep every object separate, including the muted test variant.
ifeq ($(IMAGE),1)
TARGET      := $(TARGET)-image
BUILD       := $(BUILD)-image
endif
SOURCES     := source
DATA        := data
RADIO_DIR   := ../lanes/r2-music
INCLUDES    := include $(SOURCES) $(RADIO_DIR)

APP_TITLE       := Metropolis Street Racer 3DS
APP_DESCRIPTION := Clean-room port; needs owner asset pack
APP_AUTHOR      := rzkowskii

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
# -ffp-contract=off is required by the verified vehicle_*.c ports (no fused multiply-add); applied to every file.
CFLAGS   := -g -Wall -O2 -mword-relocations -ffunction-sections -ffp-contract=off $(ARCH)
CFLAGS  += $(INCLUDE) -D__3DS__
ifeq ($(IMAGE),1)
CFLAGS  += -DMSR_ROMFS
endif
# Reproducible build (lane 6.4): the sources never use __DATE__/__TIME__, absolute build paths are mapped away
# (both spellings of the folder, /tmp and /private/tmp) and SOURCE_DATE_EPOCH is fixed, so two builds of the same
# source give byte-identical .3dsx/.smdh/.elf wherever and whenever they run (tools/repro_build.sh checks it).
# MSR_BUILD_ID (build_id.h, shown in the log header and the debug footer) is the first 8 hex digits of the sha256 of
# the sources and this Makefile, so equal sources give an equal id.
export SOURCE_DATE_EPOCH ?= 1764460800
ifeq ($(origin MSR_BUILD_ID),undefined)
MSR_BUILD_ID := $(shell cat $(sort $(wildcard $(TOPDIR)/source/*.c $(TOPDIR)/source/*.h $(TOPDIR)/source/*.pica $(TOPDIR)/$(RADIO_DIR)/*.c $(TOPDIR)/$(RADIO_DIR)/*.h)) $(TOPDIR)/Makefile | (shasum -a 256 2>/dev/null || sha256sum) | cut -c1-8)
endif
export MSR_BUILD_ID
CFLAGS  += -DMSR_BUILD_ID=\"$(MSR_BUILD_ID)\" -ffile-prefix-map=$(TOPDIR)=. -ffile-prefix-map=$(realpath $(TOPDIR))=.
# Pack archive (tools/vpak.py): vfs.h redirects every fopen()/stat() so that circuits/... and vehicles/... paths read from
# <pack root>/msr.vpak when it holds them and from loose files otherwise. No game source changes.
CFLAGS  += -include $(TOPDIR)/source/vfs.h
# Audio master mute (qa/integration/AUDIO-WIRE.md): every build is muted at compile time unless `make AUDIO_ALLOW_SOUND=1`.
# Test and QA builds must never set it.
ifeq ($(AUDIO_ALLOW_SOUND),1)
CFLAGS  += -DAUDIO_ALLOW_SOUND
endif
# UX1 hardware playtest variant: `make HW=1` -> msr3ds-hw.3dsx in build-hw. Sound is compiled in but OFF at run time until
# the player turns it on (bottom screen; saved in the settings trailer). Every automated/emulator run stays at master 0
# (test-run lock). The default build (no HW) is unchanged: compile-time mute.
ifeq ($(HW),1)
CFLAGS  += -DAUDIO_ALLOW_SOUND -DMSR_HW_BUILD
endif
# Console candidate: `make HW=1 PACK_STRICT=1` refuses a pack whose root stamp lacks this source's data_rev
# (source/pack_rev.h, packstamp.c). Other builds only warn. Changing it recompiles packstamp.o (pack-strict.flag).
ifeq ($(PACK_STRICT),1)
CFLAGS  += -DMSR_PACK_STRICT
endif
CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++11
ASFLAGS  := -g $(ARCH)
LDFLAGS  = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) -Wl,--wrap=svcBreak -Wl,--wrap=abort
LIBS     := -lcitro2d -lcitro3d -lctru -lm
LIBDIRS  := $(CTRULIB)

ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT  := $(CURDIR)/$(TARGET)
export TOPDIR  := $(CURDIR)
export VPATH   := $(foreach dir,$(SOURCES) $(RADIO_DIR),$(CURDIR)/$(dir)) \
                  $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CFILES      += race_radio.c radio_audio.c radio_runner.c radio_voice_3ds.c
CPPFILES    := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
SFILES      := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))
PICAFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.v.pica)))
SHLISTFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.shlist)))
BINFILES    := $(foreach dir,$(DATA),$(notdir $(wildcard $(dir)/*.*)))

ifeq ($(strip $(CPPFILES)),)
export LD := $(CC)
else
export LD := $(CXX)
endif

export OFILES_SOURCES := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o) $(SFILES:.s=.o)
export OFILES_BIN     := $(addsuffix .o,$(BINFILES)) \
                         $(PICAFILES:.v.pica=.shbin.o) $(SHLISTFILES:.shlist=.shbin.o)
export OFILES := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES := $(PICAFILES:.v.pica=_shbin.h) $(SHLISTFILES:.shlist=_shbin.h) \
                 $(addsuffix .h,$(subst .,_,$(BINFILES)))
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export _3DSXDEPS := $(if $(NO_SMDH),,$(OUTPUT).smdh)

ifeq ($(strip $(ICON)),)
  icons := $(wildcard *.png)
  ifneq (,$(findstring $(TARGET).png,$(icons)))
    export APP_ICON := $(TOPDIR)/$(TARGET).png
  else ifneq (,$(findstring icon.png,$(icons)))
    export APP_ICON := $(TOPDIR)/icon.png
  endif
else
  export APP_ICON := $(TOPDIR)/$(ICON)
endif

ifeq ($(strip $(NO_SMDH)),)
  export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh
endif

.PHONY: all clean
all: $(BUILD) $(DEPSDIR)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf

ifneq ($(BUILD),$(DEPSDIR))
$(DEPSDIR):
	@mkdir -p $@
endif

else
#---------------------------------------------------------------------------------

$(OUTPUT).3dsx: $(OUTPUT).elf $(_3DSXDEPS)
$(OFILES_SOURCES): $(HFILES)

# Both ports define vehicleHorizontalSpeed; vehicle_mainstep.h renames it per module (see qa/VEHICLE-SIM.md).
# GNU make target-specific variables are appended to the recipe of 3ds_rules' %.o: %.c rule.
vehicle_gearbox.o vehicle_drivetrain.o: CFLAGS += -DvehicleHorizontalSpeed=vehicleGearboxHorizontalSpeed

$(OUTPUT).elf: $(OFILES)

# A change anywhere in the source tree changes the ID in these objects,
# even when their included headers have not changed.
main.o race_report.o race_tick.o: build-id.flag
build-id.flag: FORCE
	@printf '%s\n' "$$MSR_BUILD_ID" | cmp -s - $@ || printf '%s\n' "$$MSR_BUILD_ID" > $@

packstamp.o: pack-strict.flag
pack-strict.flag: FORCE
	@echo 'strict=$(PACK_STRICT)' | cmp -s - $@ || echo 'strict=$(PACK_STRICT)' > $@
.PHONY: FORCE

%.bin.o %_bin.h: %.bin
	@echo $(notdir $<)
	@$(bin2o)

.PRECIOUS: %.shbin
%.shbin.o %_shbin.h: %.shbin
	$(SILENTMSG) $(notdir $<)
	$(bin2o)

-include $(DEPSDIR)/*.d

endif
#---------------------------------------------------------------------------------
