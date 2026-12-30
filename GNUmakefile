# User-owned build entry point.
#
# GNU Make prefers this file over Makefile.  STM32CubeMX remains the sole owner
# of Makefile, while project-specific sources are maintained in project.mk.
APP ?= show
EDGE ?= standard
ifeq ($(APP),show)
override BUILD_DIR := build_show
else ifeq ($(APP),menu)
override BUILD_DIR := build_menu
else ifeq ($(APP),tarot)
override BUILD_DIR := build_tarot
else ifneq ($(APP),bench)
$(error APP must be show, bench, tarot or menu)
else ifeq ($(EDGE),compact)
override BUILD_DIR := build_compact
else ifneq ($(EDGE),standard)
$(error EDGE must be standard or compact)
endif
include Makefile
include project.mk
