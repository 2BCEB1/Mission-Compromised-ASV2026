create stream cfdp_in as select substring(packet, 16) as pdu from tm_realtime where extract_short(packet, 0) = 2242
create stream cfdp_out (gentime TIMESTAMP, entityId long, seqNum int, pdu binary)
