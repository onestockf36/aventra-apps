# Host tests need a C compiler and Python 3 with Pillow and pyelftools. The worker needs GCC for 32-bit ARM Linux.
# The installer needs Go. See "Build" in README.md.
PYTHON ?= python3
FONT ?= Sora-SemiBold.otf
WORKER = build/camdeck-view-worker-qnx
WORKER_SOURCE = native/src/hindsight_worker.c native/src/camera_request.c native/src/most/dsi_client.c native/src/most/dsi_bind.c
HEADERS = $(wildcard native/src/*.h native/src/most/*.h native/tests/*.h)

.PHONY: test test-arm worker package installer clean

test: build/test-hindsight build/payload
	./build/test-hindsight
	$(PYTHON) tools/test_make_hindsight.py
	cd installer && go vet . && go test .

test-arm: $(WORKER)
	sh native/tests/test_hindsight_arm.sh $<

worker: $(WORKER)

package: $(WORKER)
	$(PYTHON) tools/make_hindsight.py $< packages/hindsight.zip --font "$(FONT)"

installer:
	sh installer/build.sh dist

clean:
	rm -rf build dist installer/payload

build/test-hindsight: $(WORKER_SOURCE) native/tests/test_hindsight.c native/tests/fake_dsi.c $(HEADERS)
	mkdir -p build
	$(CC) -O2 -std=c99 -Wall -Wextra -Werror -pthread -DMOST_HOST -DHINDSIGHT_TEST -DCONNECT_MS=1000 -Inative/src -Inative/tests $(filter %.c,$^) -o $@

$(WORKER): $(WORKER_SOURCE) $(HEADERS) $(wildcard native/qnx/*.* native/qnx/include/*.h)
	mkdir -p build
	sh native/qnx/build.sh $@

# go:embed reads installer/payload, so it must exist before the installer compiles.
build/payload: packages/hindsight.zip third_party/gaugedeck-fileops tools/stage_payload.py
	mkdir -p build
	$(PYTHON) tools/stage_payload.py installer/payload
	touch $@
