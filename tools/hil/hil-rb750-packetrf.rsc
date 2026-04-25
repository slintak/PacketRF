# hil-rb750-packetrf.rsc
# PacketRF HIL sandbox for RB750r2
# Assumes clean config after:
# /system/reset-configuration no-defaults=yes skip-backup=yes

/system identity set name=packetrf-hil-rb750

# --- IPv6 off ---
/ipv6 settings set disable-ipv6=yes

# --- L2 home side: ether1 uplink + ether2 RPi/home-LAN access ---
/interface bridge
add name=bridge-home protocol-mode=none comment="Home LAN bridge: ether1 uplink + ether2 RPi"

# Put ether1 and ether2 into one bridge (acts like a tiny switch)
/interface bridge port
add bridge=bridge-home interface=ether1
add bridge=bridge-home interface=ether2

# MikroTik itself gets address from home LAN DHCP on the bridge
/ip dhcp-client
add interface=bridge-home disabled=no add-default-route=yes use-peer-dns=yes comment="WAN/home LAN via DHCP"

# --- Test subnets on dedicated routed ports ---
/ip address
add address=192.168.40.1/24 interface=ether3 comment="PacketRF test net 1"
add address=192.168.41.1/24 interface=ether4 comment="PacketRF test net 2"

# --- DHCP pools ---
/ip pool
add name=pool40 ranges=192.168.40.10-192.168.40.20
add name=pool41 ranges=192.168.41.10-192.168.41.20

# --- DHCP servers ---
/ip dhcp-server
add name=dhcp40 interface=ether3 address-pool=pool40 disabled=no
add name=dhcp41 interface=ether4 address-pool=pool41 disabled=no

/ip dhcp-server network
add address=192.168.40.0/24 gateway=192.168.40.1 comment="HIL test net 1"
add address=192.168.41.0/24 gateway=192.168.41.1 comment="HIL test net 2"

# --- No NAT ---
/ip firewall nat
remove [find]

# --- Minimal firewall only for subnet isolation ---
# Keep LAN/RPi access to both test nets, but block eth3 <-> eth4 routed traffic.
/ip firewall filter
remove [find]
/ip firewall filter
add chain=forward action=drop src-address=192.168.40.0/24 dst-address=192.168.41.0/24 comment="Block test net 1 -> test net 2"
add chain=forward action=drop src-address=192.168.41.0/24 dst-address=192.168.40.0/24 comment="Block test net 2 -> test net 1"

# --- Reduce unwanted discovery / management noise ---
/ip neighbor discovery-settings
set discover-interface-list=none

/tool mac-server
set allowed-interface-list=none

/tool mac-server mac-winbox
set allowed-interface-list=none
