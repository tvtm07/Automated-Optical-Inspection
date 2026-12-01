# Model sources restored for the AOI pipeline

The working tree contained different generated models from those used by
the delivered AOI firmware. The UART hardware test exposed this mismatch:
the detector reported a 307200-byte input (320x320x3), while the AOI tile
extractor writes 491520 bytes (640x256x3). The old generated models also
used different flash addresses and classifier geometry.

The following generated files were restored byte-for-byte from the original
`Phase4_AOI_BanGiao.zip` in the parent AOI Project directory:

- `STM32N6570-DK/network.c`, `network.h`, `network_ecblobs.h`,
  `stai_network.c`, `stai_network.h`.
- `cls/network_cls.c`, `network_cls.h`, `network_cls_ecblobs.h`,
  `stai_network_cls.c`, `stai_network_cls.h`.

Detector: `best_int8_pad_tail_OE_3_3_1`, CHW 1x3x256x640, 491520 bytes,
weights at 0x70380000. Classifier: `model2_int8_OE_3_3_1`, CHW 1x3x128x128,
49152 bytes, weights at 0x70700000.

The archive's `network_data.hex` and `network_cls_data.hex` SHA-256 hashes
match the files in `Binary_DaBuild` exactly. The hardware test did not write
NOR weights. The older `*_atonbuf.xSPI2.raw` files in these directories are
not used by this restored firmware and must not be substituted for the
delivered model weights.

`NeuralNetwork_init()` now checks model input byte counts, dimensions and
CHW flags. `Inspect_Frame()` skips AI with an LCD message on mismatch,
before writing tiles, while retaining the received image. This prevents
the buffer overflow from recurring if models are replaced later.

The earlier generated sources are backed up under
`.uart_validation/previous_models/`; the restoration manifest is
`.uart_validation/model_restore.json`.

Subsequent hardware diagnosis found the detector weights in NOR differed
from the delivered HEX at 230923 bytes in the tail. A readback was saved
before repairing only 0x70620000..0x7065FFFF. Full detector CRC now matches
0x73A94A5C; classifier CRC remains 0x01AA9877. With this repair, the board
detects 21/21 pads and executes Model 2. See `docs/PAD_OVERLAY_FIX.md` for
the exact change, backups and measured results.
