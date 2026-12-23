"""Hold every save file open for reading only, so Windows refuses any write, rename or delete until this process ends."""
import ctypes as C, ctypes.wintypes as W, os, sys, time
k = C.WinDLL("kernel32", use_last_error=True); k.CreateFileW.restype = W.HANDLE
k.CreateFileW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, C.c_void_p, W.DWORD, W.DWORD, W.HANDLE]
root = os.path.join(os.environ["LOCALAPPDATA"], "Voyage", "Saved", "SaveGames"); held = []
for d, _, names in os.walk(root):
    for n in names:
        p = os.path.join(d, n); h = k.CreateFileW(p, 0x80000000, 1, None, 3, 0, None)  # GENERIC_READ, share read only
        if h in (None, W.HANDLE(-1).value): sys.exit(f"could not hold {p}: error {C.get_last_error()}")
        held.append(h)
print(f"holding {len(held)} files", flush=True)
while True: time.sleep(3600)
