# std-hello

One std1 mod for every device whose core maps std1's shared events. A SETTINGS
row, HELLO, turns a small badge in the screen's top right corner on and off;
the badge counts the keys pressed and blinks while the sequencer runs.

It uses `std1.h` and nothing of one device: no key, LED or parameter number,
no device header, no `"core"` version. mod.json names the Digitakt mk1, but the
same folder builds for the others. To see where it links:

```
python -m elekloader.portable examples/std-hello --stock-dir path/to/stock/files
```

It subscribes to `ev_settings`, `ev_key`, `ev_seq_tick`, `ev_tick` and
`ev_draw`, and draws with `core_fill` and `core_text`. A core whose `std` map
lacks one of them is named in the checker's row.
