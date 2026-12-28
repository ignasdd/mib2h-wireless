Direct (test), for MHI2_ER_VWG13_P4521 only (MIB2 High, Harman).
Needs Wireless and the cluster map on the unit.

What it does
  Wireless Android Auto runs through a virtual USB phone. With this card the
  virtual phone only announces the phone. The unit's own Android Auto then
  reads the phone's Wi-Fi connection itself. If that is not possible it uses
  the virtual USB phone, as before. A phone on a cable is not touched.

Install
  1. Copy everything to an empty SD card (FAT32).
  2. Card in. The software update starts by itself, or start it by hand.
     The unit restarts. direct/update_result.txt on the card says "Installed".

Compare
  Green menu > Direct > "1. Change way: direct / USB". It counts from the next
  connection: switch Bluetooth on the phone off and on. No restart needed.
  After each drive: "2. Status, and save the log", BEFORE the unit restarts.
  The log compares both ways: how busy the unit is, free memory, silences.

If Android Auto does not start
  Green menu > Direct > 2 (saves the log), then 1 (back to USB).
  Still nothing: "4. Uninstall", then restart the unit.

Uninstall
  Green menu > Direct > "4. Uninstall", then restart the unit at once.
  Or move UNINSTALL.txt into the direct folder and run the update again.
