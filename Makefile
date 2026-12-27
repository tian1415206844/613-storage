CXX ?= g++
CPPFLAGS += -I. -D_FILE_OFFSET_BITS=64
CXXFLAGS += -std=c++17 -Wall -Wextra -Werror -pedantic -pthread -O2 -g
LDLIBS += -lcrypto
SOURCES := master/metadata/catalog.cpp master/recovery/verify.cpp master/control/files.cpp master/aggregation/layout.cpp ext4-reliability/posix_branch.cpp
BUILD ?= build


OBJECTS := $(SOURCES:%.cpp=$(BUILD)/%.o)
.PHONY: all demo check flow flow-live flow-check baseline recovery-check posix-check stages-check verify
all: $(BUILD)/demo $(BUILD)/check $(BUILD)/restart

$(BUILD):
	mkdir -p $@

$(BUILD)/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@

$(BUILD)/demo: $(BUILD)/examples/demo.o $(OBJECTS)
$(BUILD)/check: $(BUILD)/tests/check.o $(OBJECTS)
$(BUILD)/flow: $(BUILD)/examples/flow/main.o $(OBJECTS)
$(BUILD)/metadata_observation: $(BUILD)/tests/metadata_observation.o $(OBJECTS)
$(BUILD)/recovery: $(BUILD)/tests/recovery.o $(OBJECTS)
$(BUILD)/restart: $(BUILD)/examples/restart.o $(OBJECTS)
$(BUILD)/demo $(BUILD)/check $(BUILD)/flow $(BUILD)/metadata_observation $(BUILD)/recovery $(BUILD)/restart:
	$(CXX) $(CXXFLAGS) $^ $(LDLIBS) -o $@

-include $(OBJECTS:.o=.d) $(BUILD)/examples/demo.d $(BUILD)/tests/check.d $(BUILD)/examples/flow/main.d $(BUILD)/tests/metadata_observation.d $(BUILD)/tests/recovery.d $(BUILD)/examples/restart.d

demo: $(BUILD)/demo
	$(BUILD)/demo

check: $(BUILD)/check
	$(BUILD)/check

flow: $(BUILD)/flow
	python3 examples/flow/demo.py --binary "$(BUILD)/flow"

flow-live: $(BUILD)/flow
	python3 examples/flow/demo.py --binary "$(BUILD)/flow" --live

flow-check: $(BUILD)/flow
	python3 examples/flow/demo.py --binary "$(BUILD)/flow" --check

$(BUILD)/record_example: examples/posix/record_example.c | $(BUILD)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 $< -o $@

baseline: $(BUILD)/metadata_observation
	$(BUILD)/metadata_observation

recovery-check: $(BUILD)/recovery
	$(BUILD)/recovery

posix-check: $(BUILD)/record_example
	@set -e; d=$$(mktemp -d "$(BUILD)/posix.XXXXXX"); \
	trap 'rm -f "$$d/stream.bin"; rmdir "$$d"' EXIT; \
	$(BUILD)/record_example "$$d/stream.bin"; \
	printf 'ABCDEFGHIJKLMNOPQRSTuvwxyz' | cmp - "$$d/stream.bin"; echo 'POSIX PASS cmp=equal'
	python3 tests/short_write.py

stages-check: | $(BUILD)
	python3 tests/metadata_stages.py

verify: check flow-check posix-check baseline recovery-check stages-check $(BUILD)/restart

.PHONY: example-check
$(BUILD)/ranges: $(BUILD)/docs/算例/范围核对.o $(OBJECTS)
	$(CXX) $(CXXFLAGS) $^ $(LDLIBS) -o $@

$(BUILD)/layouts: $(BUILD)/docs/算例/布局推演.o $(BUILD)/master/aggregation/layout.o
	$(CXX) $(CXXFLAGS) $^ -o $@

-include $(BUILD)/docs/算例/范围核对.d $(BUILD)/docs/算例/布局推演.d
example-check: $(BUILD)/ranges $(BUILD)/layouts
	$(BUILD)/ranges
	$(BUILD)/layouts
