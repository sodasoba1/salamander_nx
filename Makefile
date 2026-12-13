#---------------------------------------------------------------------------------
# Salamander -- Nintendo Switch wrapper (32-bit / AArch32), android32 runtime.
# Ships NO game code and NO game assets: the player's own APK is read at run time.
# ./build.sh runs runtime/tools/docker_build.sh. Output: salamander_nx.nsp.
#---------------------------------------------------------------------------------
TARGET               := salamander_nx
PORT_NPDM_PROGRAM_ID := 0x0100000000005A1A
PORT_NPDM_VERSION    := 0.0.1
PORT_NPDM_MAIN_STACK := 0x400000
include runtime/runtime.mk
