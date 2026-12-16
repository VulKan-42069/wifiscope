# Third-party data notice

## OUI vendor names

`src/core/oui_table.cpp` contains a generated lookup table of 40,465 MAC address block prefixes
and organization names. The table was generated from the Wireshark `manuf` file
(`tshark -G manuf`), whose canonical location is:

https://www.wireshark.org/download/automated/data/manuf.gz

Wireshark is free software distributed under the GNU General Public License version 2 or later
(GPL-2.0-or-later); the `manuf` data is part of the Wireshark distribution and its copyright
belongs to the Wireshark project and contributors. WiFiScope does not link Wireshark code, but the
generated vendor table is derived from that data. If you redistribute WiFiScope beyond this
coursework project, either comply with the Wireshark license for the table or regenerate the table
from another permissible source, such as the IEEE OUI registry.

The table is used only to attach a human-readable vendor name to a MAC address; all protocol
decoding and scanning is implemented in this repository.
