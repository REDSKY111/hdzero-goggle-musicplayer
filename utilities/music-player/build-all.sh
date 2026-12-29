#!/bin/bash
# Builds the music player for every HDZero goggle and zips each one for a release.
# The zips land in out/music-player/. Each one only works on the model in its name.
set -e
cd "$(dirname "$0")/../.."

bash setup.sh automated_build

out=out/music-player
rm -rf "$out"
for model in goggle boxpro goggle2; do
    make -C "build_$model" -j"$(nproc)" HDZGOGGLE
    mkdir -p "$out/$model"
    cp "build_$model/HDZGOGGLE" utilities/music-player/develop.sh "$out/$model/"
    (cd "$out/$model" && cmake -E tar cf "../HDZero-music-$model.zip" --format=zip HDZGOGGLE develop.sh)
done

echo
echo "Done:"
ls -l "$out"/*.zip
