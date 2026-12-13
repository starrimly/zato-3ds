# Repair notes

The classroom (ep1_00818) and café (ep2d1_02621) leave two expression tags at centre.
The old per-position accumulator reset for every texture on both eyes. Its last update at 60 Hz
left approximately 0.09 opacity. The compiler now records actor identity in a reserved texture
metadata byte. Scene composition ignores covered poses without destroying tags needed by HIDE,
rollback or old saves. Script transitions alone control opacity. Gate 2 visits both scenes.

The same walk stopped at PC 8 when skipping a blocking transition. It also exposed stale chapter
labels and a hidden ADV window after NVL. The test uses the production VM, font lookup and string
loader with host GPU and audio stubs. A second process opens the first process’s save.

Keep timed text layout and video subtitles separate from decoding. Derive chapter snapshots from
the VM chapter table, keep presentation preferences out of manual save records and drive the
archive from live script and audio state. Measure frame times on hardware, never in the host stub.
