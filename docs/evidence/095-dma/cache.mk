# SPDX-License-Identifier: GPL-3.0-only
dma-cache-test: lib6-store-test
	$(CC) $(M6_MODEL) -DCOMPUTE_M7=1 -DCOMPUTE_UNIFIED=1 -O1 -DCOMPUTE_LIB6=1 -DCOMPUTE_ADAPTIVE=1 -DCOMPUTE_WET=1 -DLLFX_SAMPLE_RATE=48000 \
	    -ffunction-sections -fdata-sections -Wl,--gc-sections $(M6_AUDIO) modules/kentaur/kentaur.c build/host/store-mistress.o build/host/store-wet-delay.o docs/evidence/095-dma/cache.c -lm -o build/host/dma-cache
	build/host/dma-cache
