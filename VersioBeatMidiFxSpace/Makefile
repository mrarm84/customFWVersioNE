# Project Name
TARGET = VersioBeatMidiFxSpace


# Sources (DSP is header-only in ../common and ../StarLabCommon)
CPP_SOURCES = VersioBeatMidiFxSpace.cpp

# Library Locations
LIBDAISY_DIR = ../libDaisy
DAISYSP_DIR = ../DaisySP

# No USB MIDI any more. The build still runs from SRAM through the Daisy
# bootloader as before (make program-dfu), so flashing does not change.
APP_TYPE = BOOT_SRAM
OPT = -O2

# shared DSP engines (header-only) + C++17
C_INCLUDES = -I../common
CPP_STANDARD = -std=gnu++17

SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
include $(SYSTEM_FILES_DIR)/Makefile
