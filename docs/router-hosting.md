# Binary Web: modem/USB hosting checklist

## 1. Prepare storage

The Aidata WR854GVR manual describes its USB 2.0 port as a connection for a USB storage device used for sharing. This means a USB flash drive or external storage device is the practical starting point; do not try to repurpose the router's firmware storage.

1. Connect a USB flash drive to the router.
2. Open the router's local admin page (often `http://192.168.1.1`; use the address printed in your router's documentation if different).
3. Find the USB, Storage, or File Sharing section and confirm that the drive is detected.
4. Create/use a folder such as `BinaryWeb` if the firmware exposes folder management, then copy `main.bwpkg` there using the sharing method the firmware supports.

## 2. Confirm that the router actually serves HTTP/HTTPS files

A USB/SMB/FTP share is not automatically a web URL. Look for an explicit HTTP/HTTPS file-sharing or web-server feature and use the direct URL it gives you for the package. Do not guess the URL path from the router's admin-page address.

If the available option is only Windows/network file sharing or FTP, `bwc run URL` cannot use that share as an HTTP URL. Keep router administration private; do not expose the admin UI, SMB, or plain FTP to the public internet. The currently available public manual information confirms the USB storage/share purpose, but does not establish that every WR854GVR firmware includes an HTTP/HTTPS file server.

## 3. Run a package

HTTPS URL (preferred):

```sh
bwc run https://HOST/PATH/main.bwpkg
```

HTTP URL for trusted local-network testing only:

```sh
bwc run --allow-http http://LAN-IP:PORT/main.bwpkg
```

The second form only works if a real HTTP server is running and serving that path. `--allow-http` is deliberately required because HTTP transfers are not encrypted or authenticated.

## 4. Temporary download cleanup

For a remote URL, BWC downloads to a restrictive temporary file, validates the BWPkg header, decompresses and checks CRC32C, generates C from the supported BWIR instructions, compiles a native program with GCC, and runs it. If the program exits successfully, BWC removes the local temporary package and its generated source/executable. The original package on the router/server is not deleted. If downloading itself fails, BWC removes the partial file. If a fully downloaded package fails validation, compilation, or execution, BWC retains it under `/tmp` for troubleshooting.

CRC32C detects accidental damage but is not a signature. Package signing is not implemented yet. Current BWIR packages support only `InitBW`, print/debug text, and `FinishBW`.

## 5. BW Protocol native path (1.0.0)

On the same host (or LAN), prefer the BW-native E2EE path:

```sh
# Server (requires bwkm kernel module loaded)
./build/bw-server --port 8443 --directory bw-sites &

# Client (two-legged ML-KEM + AES-256-GCM session encryption)
./build/bw-client get bw://127.0.0.1:8443/profile_picture.jxl
```

No HTTP URL or port forwarding is needed because the bwkm module carries frames over raw IP proto 253 and the kernel module routes by configured peer.
