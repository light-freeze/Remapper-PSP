# Builds both parts of Remapper.
#   make          -> plugin/remapper.prx and app/EBOOT.PBP, copied into dist/
#   make clean
#   make test     -> host-side unit tests for common/ (needs a native gcc)

.PHONY: all plugin app dist clean test

all: dist

plugin:
	$(MAKE) -C plugin

app:
	$(MAKE) -C app

dist: plugin app
	mkdir -p dist/SEPLUGINS dist/PSP/GAME/REMAPPER
	cp plugin/remapper.prx dist/SEPLUGINS/
	cp app/EBOOT.PBP dist/PSP/GAME/REMAPPER/

clean:
	$(MAKE) -C plugin clean
	$(MAKE) -C app clean
	rm -f common/*.o
	rm -rf dist

test:
	gcc -std=c99 -Wall -Wextra -o tests/test_remap tests/test_remap.c common/remap.c
	./tests/test_remap
