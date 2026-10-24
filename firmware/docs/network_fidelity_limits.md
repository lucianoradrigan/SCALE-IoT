# Network fidelity

The P0 channel serializes nodes, applies deterministic PER and bounded retries/backoff. Simultaneous queued nodes contend through deterministic index arbitration (possible unfairness), not collisions or DCF exponential contention windows. Initial CCA/DIFS/SIFS, association, downlink airtime, hidden nodes, capture, MCS adaptation, QoS and broker state are absent. No ns-3 equivalence is asserted. The host channel cannot create independent physical AP stations. Future real MQTT bridge uses one physical uplink and node-specific topics.

Updated implementation tracks CCA and ACK wait explicitly; initial CCA and ACK wait each use one 125-us scheduler quantum. This still is not DCF or a PHY simulation. Node-specific RX remains an injected message without downlink airtime, and only the offline protobuf codec boundary is tested against the original gateway.
