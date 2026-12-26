CXX      := x86_64-w64-mingw32-g++
WINDRES  := x86_64-w64-mingw32-windres
TARGET   := XboxShareCap.exe

SRCS     := src/main.cpp \
            src/config.cpp \
            src/input_manager.cpp \
            src/gpu_ui.cpp \
            src/backdrop.cpp \
            src/tray.cpp \
            src/ui_window.cpp \
            src/overlay.cpp \
            src/pad_commander.cpp \
            src/toast.cpp \
            src/watchdog.cpp

OBJS     := $(SRCS:.cpp=.o)
RES_OBJ  := res/app.res

CXXFLAGS := -std=c++20 -O3 -march=x86-64-v2 -mtune=generic -fomit-frame-pointer -flto=auto \
            -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type \
            -finput-charset=UTF-8 -fexec-charset=UTF-8 \
            -DUNICODE -D_UNICODE -DWINVER=0x0A00 -D_WIN32_WINNT=0x0A00 \
            -ffunction-sections -fdata-sections

LDFLAGS  := -municode -mwindows -O3 -march=x86-64-v2 -flto=auto -static -static-libgcc -static-libstdc++ \
            -Wl,--gc-sections -s

LIBS     := -luser32 -lgdi32 -ldwmapi -ld3d11 -ld2d1 -ldwrite -ldcomp -ldxgi \
            -lshell32 -lole32 -ladvapi32 -lhid -lwtsapi32 -luuid -ldinput8 -ldxguid

all: $(TARGET)

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(RES_OBJ): res/app.rc res/app.manifest res/app.ico
	$(WINDRES) -I res $< -O coff -o $@

$(TARGET): $(OBJS) $(RES_OBJ)
	$(CXX) $(OBJS) $(RES_OBJ) $(LDFLAGS) $(LIBS) -o $@

clean:
	rm -f $(OBJS) $(RES_OBJ) $(TARGET)

.PHONY: all clean
