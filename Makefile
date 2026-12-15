# Makefile for OpenTal - Pure Mikhail Tal Edition
# Compile with: make
# Clean with: make clean
# For portable builds: make PORTABLE=1

CXX ?= g++
CXXFLAGS ?= -O3
CXXFLAGS += -std=c++14 -DUSE_THREADS
# Enable POPCNT if available:
# CXXFLAGS += -DUSE_MM_POPCNT

# Architecture flags. Apple clang on macOS does not need (and on Apple Silicon
# does not understand) the x86 -march values, so leave -march unset there.
# Linux/other x86 builds keep the old native/x86-64-v3 behavior.
UNAME_S := $(shell uname -s)
UNAME_M := $(shell uname -m)

ifeq ($(UNAME_S),Darwin)
    MARCH =
else ifneq ($(filter arm64 aarch64,$(UNAME_M)),)
    # ARM64 GCC accepts -march=native; portable builds use the baseline ISA.
    ifeq ($(PORTABLE),1)
        MARCH =
    else
        MARCH = -march=native
    endif
else
    ifeq ($(PORTABLE),1)
        MARCH = -march=x86-64-v3
    else
        MARCH = -march=native
    endif
endif

ifneq ($(MARCH),)
    CXXFLAGS += $(MARCH)
endif

# Automatic dependency tracking
CXXFLAGS += -MMD -MP

# Source files
SRCDIR = sources/src
BUILDDIR = build
SOURCES = $(wildcard $(SRCDIR)/*.cpp)
OBJECTS = $(SOURCES:$(SRCDIR)/%.cpp=$(BUILDDIR)/%.o)
DEPS = $(OBJECTS:.o=.d)
TARGET = opental

# Default target
all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lpthread

# Build objects into build/ to keep the source tree clean.
$(BUILDDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(BUILDDIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Include auto-generated dependencies
-include $(DEPS)

clean:
	rm -f $(SRCDIR)/*.o $(SRCDIR)/*.d $(TARGET)
	rm -rf $(BUILDDIR)

.PHONY: all clean
