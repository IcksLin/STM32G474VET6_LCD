# Project-owned build extensions.  Do not add these entries to the CubeMX
# generated Makefile; keep all custom source/include changes in this file.

ifeq ($(APP),menu)
PROJECT_C_SOURCES := \
Code/Hardwares/lcd_hw.c \
Code/Hardwares/menu_key.c \
Code/Hardwares/zdt_x57.c \
Code/System/interrupt_callback.c \
Code/System/delay.c \
Code/GUI/app_lvgl.c \
Code/GUI/lv_port_disp.c \
Code/GUI/lv_port_indev.c

PROJECT_C_INCLUDES := \
-ICode/Hardwares \
-ICode/System \
-ICode/GUI

# LVGL v9.x vendored under Middlewares/lvgl.  Compile LVGL's own sources
# (excluding optional src/libs) and use a lv_conf.h from Middlewares/.
LVGL_DIR := Middlewares/lvgl

LVGL_SOURCES := $(filter-out $(LVGL_DIR)/src/libs/%, \
  $(wildcard $(LVGL_DIR)/src/*.c) \
  $(wildcard $(LVGL_DIR)/src/*/*.c) \
  $(wildcard $(LVGL_DIR)/src/*/*/*.c) \
  $(wildcard $(LVGL_DIR)/src/*/*/*/*.c) \
  $(wildcard $(LVGL_DIR)/src/*/*/*/*/*.c))

LVGL_C_INCLUDES := \
-I$(LVGL_DIR) \
-I$(LVGL_DIR)/include \
-I$(LVGL_DIR)/include/lvgl \
-IMiddlewares

LVGL_C_DEFS := \
-DLV_CONF_INCLUDE_SIMPLE \
-DLV_LVGL_H_INCLUDE_SIMPLE
else ifneq ($(filter show tarot,$(APP)),)
TAROT_DIR := Code/Tarot
FL_DIR := Middlewares/FontLab
PROJECT_C_SOURCES := Code/Hardwares/lcd_hw.c Code/System/interrupt_callback.c \
  $(addprefix $(TAROT_DIR)/,tarot_app.c tarot_scene.c tarot_motion.c imu660ra.c) \
  Middlewares/Fusion/FusionAhrs.c Middlewares/Fusion/FusionBias.c \
  $(addprefix $(FL_DIR)/,fontlab_mcu.c outline.c raster.c flc4.c serial_draw.c)
PROJECT_C_INCLUDES := -ICode/Hardwares -I$(TAROT_DIR) -IMiddlewares/Fusion -I$(FL_DIR)
C_DEFS += -DFL_CARRY=16 -DLCD_HW_SPI_DIV4=1
ifeq ($(APP),show)
# The subset and standalone benchmark use the encoder's same two filenames.
vpath font_data.c Code/Show
PROJECT_C_SOURCES += $(addprefix Code/Show/,show.c show_ui.c show_keys.c font_data.c \
  mv_field.c mv_flux.c mv_mesh.c) \
  $(addprefix Code/FontBench/,fb_scene.c fb_bench.c fb_app.c fb_trace.c)
PROJECT_C_INCLUDES += -ICode/Show -ICode/FontBench -I$(FL_DIR)/embedded
C_DEFS += -DSHOW_APP -DMV_LCD -DFL_SIDE=128
LDFLAGS += -Wl,--wrap=fl4_extract,--wrap=fl_prepare_window,--wrap=fl_raster_rgb565
else
C_DEFS += -DTAROT_APP -DFL_SIDE=96
endif
OPT = -O3
CFLAGS += -fstack-usage
ASM_SOURCES += $(TAROT_DIR)/tarot_assets.s
vpath %.s $(TAROT_DIR)
$(BUILD_DIR)/tarot_assets.o: $(TAROT_DIR)/deck.dat $(TAROT_DIR)/titles.flc4
$(BUILD_DIR)/$(TARGET).elf: $(BUILD_DIR)/tarot_assets.o
else
FL_DIR := Middlewares/FontLab
FB_DIR := Code/FontBench
PROJECT_C_SOURCES := Code/Hardwares/lcd_hw.c Code/System/interrupt_callback.c \
  $(FB_DIR)/font_data.c $(FB_DIR)/fb_scene.c $(FB_DIR)/fb_bench.c \
  $(FB_DIR)/fb_app.c $(FB_DIR)/fb_trace.c $(FL_DIR)/embedded/probe.c \
  $(addprefix $(FL_DIR)/,outline.c raster.c flc4.c serial_draw.c blend.c)
PROJECT_C_INCLUDES := -ICode/Hardwares -I$(FB_DIR) -I$(FL_DIR) -I$(FL_DIR)/embedded
C_DEFS += -DFONTBENCH -DFL_SIDE=128 -DFL_CARRY=16 -DLCD_HW_SPI_DIV4=1
ifeq ($(EDGE),compact)
C_DEFS += -DFL_COMPACT_EDGES=1
endif
OPT = -O3
CFLAGS += -fstack-usage
LDFLAGS += -Wl,--wrap=fl4_extract,--wrap=fl_prepare_window,--wrap=fl_raster_rgb565
endif

PROJECT_OBJECTS := $(addprefix $(BUILD_DIR)/,$(notdir $(PROJECT_C_SOURCES:.c=.o)))
LVGL_OBJECTS := $(addprefix $(BUILD_DIR)/,$(notdir $(LVGL_SOURCES:.c=.o)))

C_SOURCES += $(PROJECT_C_SOURCES) $(LVGL_SOURCES)
C_INCLUDES += $(PROJECT_C_INCLUDES) $(LVGL_C_INCLUDES)
C_DEFS += $(LVGL_C_DEFS)

vpath %.c $(sort $(dir $(PROJECT_C_SOURCES)) $(dir $(LVGL_SOURCES)))

# The generated ELF rule expands its prerequisite list while Makefile is read.
# Add custom objects explicitly so incremental builds remain correct.  Its
# existing link recipe expands OBJECTS when executed and therefore links them.
$(BUILD_DIR)/$(TARGET).elf: $(PROJECT_OBJECTS) $(LVGL_OBJECTS)
$(OBJECTS): project.mk GNUmakefile

# DAPLink over SWD. Keep the default 'all' target build-only.
OPENOCD ?= openocd
SWD_KHZ ?= 1000
DAP_CMD = "$(OPENOCD)" -f openocd.cfg -c "adapter speed $(SWD_KHZ)"

.PHONY: probe flash
probe:
	$(DAP_CMD) -c "init" -c "check_board" -c "shutdown"

flash: $(BUILD_DIR)/$(TARGET).elf
	$(DAP_CMD) -c "init" -c "check_board" -c "program {$<} verify reset exit"

.PHONY: bench-report bench-test
bench-report:
	python Tests/FontBench/report.py --elf "$(if $(filter show,$(APP)),build,$(BUILD_DIR))/$(TARGET).elf"

bench-test:
	python Tests/FontBench/check.py $(if $(filter compact,$(EDGE)),--compact)
