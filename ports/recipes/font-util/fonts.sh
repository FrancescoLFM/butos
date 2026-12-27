# Used by the recipes of the fonts: compiles the *.bdf of the current directory.
# fonts.d/<port> has their part of fonts.dir, put together by font-alias
: > fonts.list
for f in *.bdf; do
    "$HOSTDIR/bin/bdftopcf" -o "${f%.bdf}.pcf" "$f"
    gzip -n -9 -f "${f%.bdf}.pcf"
    echo "${f%.bdf}.pcf.gz $(tr -d '\r' < "$f" | sed -n 's/^FONT *//p' | head -n 1)" >> fonts.list
done

install_fonts() {
    mkdir -p "$PKG/usr/share/fonts/misc/fonts.d"
    cp *.pcf.gz "$PKG/usr/share/fonts/misc/"
    cp fonts.list "$PKG/usr/share/fonts/misc/fonts.d/$name"
}
