ROOT := $(abspath ../..)
PYTHON ?= python3
BUILD_DIR ?= $(ROOT)/build/base-ramdisk
PUBLISH_COURSE ?= 0

.PHONY: base-ramdisk

# Consumers rebuild the current explicit-manifest source image on demand.
base-ramdisk:
	cd $(ROOT) && PYTHONPATH=. $(PYTHON) -B tools/minifs/build_base_ramdisk.py --output "$(abspath $(BUILD_DIR))" $(if $(filter 1,$(PUBLISH_COURSE)),--publish-course,)
