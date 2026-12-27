# Builds every test suite (tests/<suite>/makefile) and the runner; each one
# installs into build/tests/, copied to /test of the test image by
# scripts/run_tests.sh.
ROOT ?= $(abspath ..)
SUITES = $(patsubst %/makefile,%,$(wildcard */makefile))

.PHONY: all
all:
	for s in $(SUITES); do $(MAKE) -C $$s ROOT=$(ROOT) install || exit 1; done

.PHONY: clean
clean:
	for s in $(SUITES); do $(MAKE) -C $$s ROOT=$(ROOT) clean || exit 1; done
	rm -f rt/*.o rt/*.d
