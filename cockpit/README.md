# The map in the cockpit, for wireless CarPlay

The iPhone sends a second picture for the cockpit. Over the cable, mib2h-cluster-map takes it from the unit's own CarPlay
and gives it to its player as plain H.264 on `127.0.0.1:19820`, with a word about the state in `/tmp/mibr-carplay111.state`.
Wireless CarPlay does the same: `cluster_producer.c` takes the place of the file of that name in chrzanowy's receiver
(which feeds another project's player). So there is one player, one set of settings and nothing running in between.

- `card/cp/start.sh` switches it on when the cluster map is installed with its CarPlay map on, and starts that project's
  `carplay_cluster.sh` with the receiver's process number, as the cable's CarPlay does.
- A player that connects gets the picture from the next complete frame on. With no player, frames are dropped; the phone never waits.
- While the cable's CarPlay holds the port, the receiver tries again every second.

`bash cockpit/test.sh`: the hand-over alone. `cockpit/stream_test.sh`: an encrypted stream from chrzanowy's made-up iPhone through
his receiving part and ours to a reader. `cockpit/build.sh`: the receiver with this part in it.
