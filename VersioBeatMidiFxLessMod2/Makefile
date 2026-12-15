# Project Name
TARGET = VersioBeatMidiFxLessMod2


# Sources (DSP is header-only in ../common and ../StarLabCommon)
CPP_SOURCES = VersioBeatMidiFxLessMod2.cpp

# Library Locations
LIBDAISY_DIR = ../libDaisy
DAISYSP_DIR = ../DaisySP

# No USB MIDI. Runs from SRAM through the Daisy bootloader (make program-dfu).
APP_TYPE = BOOT_SRAM
OPT = -O2

# shared DSP engines (header-only) + C++17
C_INCLUDES = -I../common
CPP_STANDARD = -std=gnu++17

SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
include $(SYSTEM_FILES_DIR)/Makefile
