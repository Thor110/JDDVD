# File formats

Everything here is a **hypothesis until confirmed** against Dredd vs Death
data with `asura-tool`. Mark each item verified (with the game version) when it
is confirmed.

## Asura containers — `src/formats/asura/`

| Magic (8 bytes) | Meaning | Status |
|---|---|---|
| `Asura   ` | Plain chunk container | parser done, unverified |
| `AsuraZlb` | Header + zlib stream that inflates to a plain container | parser done, unverified; the header is scanned for the zlib stream rather than assumed |
| `AsuraCmp` | Different, custom compression | detected, not supported |

Chunk header, 16 bytes, little-endian:

| Offset | Type | Field |
|---|---|---|
| 0 | char[4] | tag (`RSCF`, `TXTH`, ...) |
| 4 | u32 | total size, header included |
| 8 | u32 | version |
| 12 | u32 | unknown (flags?) |

A chunk with an all-zero tag or a zero size ends the list.

### Chunk tags

Fill this table from the `asura-tool scan` output.

| Tag | Seen in | Guess | Status |
|---|---|---|---|
| `RSCF` | ? | Embedded resource file: name plus raw data | unverified |
| `TXTH` | ? | Texture header | unverified |

## Other files

Fill this in from `asura-tool survey` (executable, videos, config files, and so
on).
