# Makefile for OpenTal - Pure Mikhail Tal Edition
# Compile with: make
# Clean with: make clean
# For portable builds: make PORTABLE=1

CXX = g++
CXXFLAGS = -std=c++14 -O3 -DUSE_THREADS
# Enable POPCNT if available:
# CXXFLAGS += -DUSE_MM_POPCNT

# Portable build flag - use -march=x86-64-v3 instead of -march=native
# to avoid SIGILL on different CPUs
ifeq ($(PORTABLE),1)
    CXXFLAGS += -march=x86-64-v3
else
    CXXFLAGS += -march=native
endif

# Automatic dependency tracking
CXXFLAGS += -MMD -MP

# Source files
SRCDIR = sources/src
SOURCES = $(wildcard $(SRCDIR)/*.cpp)
OBJECTS = $(SOURCES:.cpp=.o)
DEPS = $(OBJECTS:.o=.d)
TARGET = opental

# Default target
all: $(TARGET)

$(TARGET): $(OBJECTS)
	$(CXX) $(CXXFLAGS) -o $@ $^ -lpthread

# Build objects into build/ directory to keep source tree clean
BUILDDIR = build
$(BUILDDIR)/%.o: $(SRCDIR)/%.cpp
	@mkdir -p $(BUILDDIR)
	$(CXX) $(CXXFLAGS) -c $< -o $@

# Include auto-generated dependencies
-include $(DEPS)

clean:
	rm -f $(SRCDIR)/*.o $(SRCDIR)/*.d $(TARGET)
	rm -rf $(BUILDDIR)

.PHONY: all clean