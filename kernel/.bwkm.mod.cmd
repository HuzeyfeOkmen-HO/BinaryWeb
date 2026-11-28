savedcmd_bwkm.mod := printf '%s\n'   bwkm.o | awk '!x[$$0]++ { print("./"$$0) }' > bwkm.mod
