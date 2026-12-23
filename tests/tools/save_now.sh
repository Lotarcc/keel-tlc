# Saves the running game into the slot it was loaded from. Refuses unless the game runs on the test profile.
: "${KEEL:?set KEEL to the folder of Keel in the game, .../Voyage/Binaries/Win64/keel}"
k(){ MSYS_NO_PATHCONV=1 "$KEEL/keelctl.exe" "$@"; }
k call VoyageSaveGame GetSaveGameRootDirectory | grep -q Saved_KeelTest || { echo "not the test profile, nothing saved"; exit 1; }
S=$(k call VoyageGameStateSubsystem GetLastSaveSlotName | sed 's/ReturnValue = //' | tr -d '\r'); k call VoyageGameStateSubsystem RequestSaveGame InSlotName="$S"
for i in 1 2 3 4 5 6 7 8 9 10; do sleep 1; k call VoyageGameStateSubsystem HasPendingSaveGame | grep -q False && break; done; echo "saved $S at $(k call VoyageGameStateSubsystem GetLastSaveDateTime)"
