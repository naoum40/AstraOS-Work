#!/usr/bin/env bash
# ============================================================
# AstraOS - Etape "ISO 1 : branding" - Theme de demarrage Plymouth (v2)
# Collez ce script dans le terminal de votre Codespace (repo AstraOS-Work).
#
# v2 : logo officiel "logo-boot.png" (fond #1e1e1e identique), barre de
#      progression REELLE connectee au demarrage du systeme.
# v2.1 : images du dialogue mot de passe (entry/bullet) ajoutees, pour que
#        la demande de mot de passe d'un disque chiffre fonctionne aussi.
#
# Le logo est pris, dans l'ordre :
#   1. du fichier logo-boot.png a la racine du depot (si vous l'avez glisse)
#   2. du lien de telechargement fourni par Naoum (CDN)
#   3. a defaut : logo-astraos.png (secours)
#
# Les fichiers Cutefish ne sont jamais touches.
# ============================================================
set -euo pipefail

# --- Se placer a la racine du depot ---
cd "$(git rev-parse --show-toplevel)"
echo "== Depot : $(basename "$PWD") =="

# --- Garde-fou 1 : on est bien dans le bon depot ---
# Le logo de secours peut etre a la racine (logo-astraos.png) ou dans le
# dossier logo-astraos/ (emplacement actuel du depot).
LOGO_FALLBACK="logo-astraos.png"
if [ ! -f "$LOGO_FALLBACK" ] && [ -f logo-astraos/logo-astraos.png ]; then
  LOGO_FALLBACK="logo-astraos/logo-astraos.png"
fi
if [ ! -d plymouth-theme ] || [ ! -f "$LOGO_FALLBACK" ]; then
  echo "ERREUR : ce dossier ne ressemble pas au depot AstraOS-Work."
  exit 1
fi

# --- Garde-fou 2 : modifications non sauvegardees ? (logo-boot.png non suivi tolere) ---
DIRTY="$(git status --porcelain | grep -v '^?? logo-boot.png$' || true)"
if [ -n "$DIRTY" ]; then
  echo "ERREUR : vous avez des modifications non sauvegardees dans le depot."
  echo "Sauvegardez-les d'abord (commit), puis relancez ce script."
  git status --short
  exit 1
fi

# --- Garde-fou 3 : derniere version du depot (sans rien ecraser) ---
echo "== Mise a jour depuis GitHub =="
# Si logo-boot.png existe en fichier non-suivi, on l'ecarte le temps du pull
# pour qu'il ne bloque jamais la mise a jour.
RESTORE_LOGO=0
if [ -f logo-boot.png ] && ! git ls-files --error-unmatch logo-boot.png >/dev/null 2>&1; then
  mv logo-boot.png /tmp/astraos-logo-boot.keep
  RESTORE_LOGO=1
fi
if ! git pull --ff-only origin main; then
  if [ "$RESTORE_LOGO" = "1" ] && [ -f /tmp/astraos-logo-boot.keep ]; then
    mv /tmp/astraos-logo-boot.keep logo-boot.png
  fi
  echo "ERREUR : mise a jour impossible (voir le message au-dessus)."
  exit 1
fi
if [ "$RESTORE_LOGO" = "1" ] && [ ! -f logo-boot.png ] && [ -f /tmp/astraos-logo-boot.keep ]; then
  mv /tmp/astraos-logo-boot.keep logo-boot.png
  RESTORE_LOGO=0
fi

# --- Garde-fou 4 : python3 disponible (generation des images de la barre) ---
if ! command -v python3 >/dev/null 2>&1; then
  echo "ERREUR : python3 introuvable dans ce Codespace."
  exit 1
fi

# --- Preparation du dossier du theme ---
THEME_DIR="plymouth-theme/astraos-logo"
LOGO_OUT="$THEME_DIR/astraos-boot.png"
mkdir -p "$THEME_DIR"

# ============================================================
# 1) LE LOGO OFFICIEL
# ============================================================
if [ -f logo-boot.png ]; then
  cp logo-boot.png "$LOGO_OUT"
  echo "== Logo : logo-boot.png (fichier du depot) =="
else
  echo "== Logo : logo-boot.png absent, telechargement... =="
  if curl -fsSL --max-time 20 -o "$LOGO_OUT" \
      "https://z-cdn-media.chatglm.cn/files/b599e944-6c47-42ff-897c-45ed08ca8ee1.png?auth_key=1898561126-eed818eeae4c4d49a98259e646ae5d6a-0-c51669783a7bc0cb76404ac8b9744b88"; then
    echo "Logo telecharge."
  else
    cp "$LOGO_FALLBACK" "$LOGO_OUT"
    echo "ATTENTION : telechargement impossible, logo de secours ($LOGO_FALLBACK) utilise."
    echo "Pour le vrai logo : glissez logo-boot.png a la racine du depot et relancez."
  fi
fi

# Validation : c'est bien un PNG
python3 - <<'PYEOF'
data = open("plymouth-theme/astraos-logo/astraos-boot.png", "rb").read(8)
assert data == b"\x89PNG\r\n\x1a\n", "ERREUR : le logo n'est pas un PNG valide"
print("Logo PNG valide.")
PYEOF

# ============================================================
# 1 bis) LES IMAGES DU DIALOGUE MOT DE PASSE (disque chiffre)
#    Le script d'affichage utilise entry.png / bullet.png (et -2x).
#    On les copie depuis le theme Cutefish d'origine (simple
#    duplication : aucun fichier Cutefish n'est modifie).
#    Secours si le theme Cutefish est absent : generation simple.
# ============================================================
ASSET_SRC="plymouth-theme/cutefish-logo"
for name in entry.png entry-2x.png bullet.png bullet-2x.png; do
  if [ -f "$ASSET_SRC/$name" ]; then
    cp -f "$ASSET_SRC/$name" "$THEME_DIR/"
  fi
done

if [ ! -f "$THEME_DIR/entry.png" ] || [ ! -f "$THEME_DIR/entry-2x.png" ] \
   || [ ! -f "$THEME_DIR/bullet.png" ] || [ ! -f "$THEME_DIR/bullet-2x.png" ]; then
  echo "ATTENTION : images du dialogue Cutefish introuvables, generation de secours."
  python3 - <<'PYEOF'
import struct, zlib, os

def chunk(tag, data):
    c = struct.pack(">I", len(data)) + tag + data
    return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

def rgba_png(w, h, pixels):
    rows = b""
    for y in range(h):
        rows += b"\x00"
        for x in range(w):
            rows += bytes(pixels[y * w + x])
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)  # RGBA
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))

def inside(x, y, w, h, r, inset):
    if x < inset or y < inset or x >= w - inset or y >= h - inset:
        return False
    ri = r - inset
    dx = min(x - inset, (w - inset - 1) - x)
    dy = min(y - inset, (h - inset - 1) - y)
    if dx >= ri or dy >= ri:
        return True
    return (ri - dx) ** 2 + (ri - dy) ** 2 <= ri * ri

def entry_field(w, h, r, t):
    px = []
    for y in range(h):
        for x in range(w):
            if inside(x, y, w, h, r, 0) and not inside(x, y, w, h, r, t):
                px.append((255, 255, 255, 110))      # bordure
            elif inside(x, y, w, h, r, t):
                px.append((255, 255, 255, 26))       # interieur discret
            else:
                px.append((0, 0, 0, 0))
    return rgba_png(w, h, px)

def dot(size, rad):
    px = []
    c = (size - 1) / 2
    for y in range(size):
        for x in range(size):
            d = ((x - c) ** 2 + (y - c) ** 2) ** 0.5
            if d <= rad - 0.5:
                a = 255
            elif d <= rad + 0.5:
                a = int(255 * (rad + 0.5 - d))
            else:
                a = 0
            px.append((255, 255, 255, a))
    return rgba_png(size, size, px)

base = "plymouth-theme/astraos-logo/"
plan = {"entry.png": entry_field(240, 24, 7, 2), "entry-2x.png": entry_field(480, 48, 14, 4),
        "bullet.png": dot(8, 3), "bullet-2x.png": dot(16, 6)}
for name, blob in plan.items():
    if not os.path.exists(base + name) or os.path.getsize(base + name) == 0:
        open(base + name, "wb").write(blob)
        print("Secours genere :", name)
PYEOF
fi
echo "== Images du dialogue mot de passe presentes. =="

# ============================================================
# 2) LES IMAGES DE LA BARRE DE PROGRESSION (generees)
#    track = piste grise, fill = remplissage indigo #818cf8
# ============================================================
python3 - <<'PYEOF'
import struct, zlib

def solid_png(w, h, rgb):
    rows = b""
    for y in range(h):
        rows += b"\x00"
        for x in range(w):
            rows += bytes(rgb)

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)  # RGB
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b""))

open("plymouth-theme/astraos-logo/progress-track.png", "wb").write(solid_png(8, 8, (58, 58, 62)))
open("plymouth-theme/astraos-logo/progress-fill.png", "wb").write(solid_png(8, 8, (129, 140, 248)))
print("Images de la barre generees (track + fill).")
PYEOF

# ============================================================
# 3) LE FICHIER DE DESCRIPTION DU THEME
# ============================================================
cat > "$THEME_DIR/astraos-logo.plymouth" <<'PLEOF'
[Plymouth Theme]
Name=AstraOS Boot
Description=AstraOS boot splash (official boot logo + real boot progress)
ModuleName=script

[script]
ImageDir=/usr/share/plymouth/themes/astraos-logo
ScriptFile=/usr/share/plymouth/themes/astraos-logo/astraos-logo.script
PLEOF

# ============================================================
# 4) LE SCRIPT D'AFFICHAGE
#    Base : script Cutefish eprouve (GPL-2.0, Charlie Brej et al.)
#    Fond #1e1e1e identique au logo officiel, logo auto-redimensionne,
#    barre de progression REELLE (Plymouth.SetBootProgressFunction),
#    dialogue mot de passe disque chiffre conserve.
# ============================================================
cat > "$THEME_DIR/astraos-logo.script" <<'PLEOF'
/*
    AstraOS boot splash (official boot logo).

    Derived from the Cutefish "cutefish-logo" plymouth script, which is based
    on work by:
        Copyright (C) 2016 Uri Herrera <uri_herrera@nitrux.in>
        Copyright (C) 2013 Frederic Gaudet <fred@linuxmint.com>
        Original script by Charlie Brej <cbrej@cs.man.ac.uk>
    Licensed under the GNU General Public License v2 or later.

    AstraOS adaptations (2026):
        - flat #1e1e1e background, identical to the official boot logo
        - official "AstraOS" wordmark, auto-scaled to the screen
        - real boot progress bar (Plymouth boot progress, monotonic clamp)
        - encrypted-disk password prompt renamed for astraos-root
*/

/* ---- Screen scale (2x on high-resolution panels) ---- */
scale = 1;
suffix = "";
if (Window.GetHeight() >= 1400)
  {
    scale = 2;
    suffix = "-2x";
  }

/* ---- Background: exactly the boot logo background (#1e1e1e) ---- */
Window.SetBackgroundTopColor (0.1176, 0.1176, 0.1176);
Window.SetBackgroundBottomColor (0.1176, 0.1176, 0.1176);

/* ---- Logo: official boot logo, centred, fixed display width ---- */
logo.full_image = Image("astraos-boot.png");
logo.image = logo.full_image.ScaleWidth(380 * scale);
logo.sprite = Sprite(logo.image);
logo.sprite.SetX (Window.GetWidth()  / 2 - logo.image.GetWidth()  / 2);
logo.sprite.SetY (Window.GetHeight() / 2 - logo.image.GetHeight() / 2);
logo.sprite.SetOpacity (1);
logo.sprite.SetZ (10000);

logo_bottom = logo.sprite.GetY() + logo.image.GetHeight();

/* ---- Progress bar: real boot progress ----
    The track is the empty bar, the fill grows from the left.
    Assets are 8x8 solid PNGs scaled here to the bar size. */
bar_width = 240 * scale;
bar_height = 4 * scale;
bar_x = Math.Int(Window.GetWidth() / 2 - bar_width / 2);
bar_y = Math.Int(logo_bottom + 56 * scale);
bar_progress = 0;

track.image = Image("progress-track.png");
track.image = track.image.ScaleWidth(bar_width);
track.image = track.image.ScaleHeight(bar_height);
track.sprite = Sprite(track.image);
track.sprite.SetX (bar_x);
track.sprite.SetY (bar_y);
track.sprite.SetZ (100);

fill.raw = Image("progress-fill.png");
fill.sprite = Sprite();
fill.sprite.SetX (bar_x);
fill.sprite.SetY (bar_y);
fill.sprite.SetZ (101);
fill.sprite.SetOpacity (0);

fun bar_update (width_pixels)
  {
    img = fill.raw.ScaleWidth(width_pixels);
    img = img.ScaleHeight(bar_height);
    fill.sprite.SetImage(img);
    fill.sprite.SetOpacity(1);
  }

/* ---- Dialogue geometry (positions from the proven upstream script) ---- */
prompt_y = logo_bottom + 24 * scale;
entry_y = prompt_y + 32 * scale;
message_y = entry_y + 52 * scale;

fun text_image (text, brightness)
  {
    return Image.Text(text, brightness, brightness, brightness, 1, "Sans " + 11 * scale);
  }

fun show_centred (sprite, image, y)
  {
    sprite.SetImage(image);
    sprite.SetPosition(Math.Int(Window.GetWidth() / 2 - image.GetWidth() / 2), y, 10000);
    sprite.SetOpacity(1);
  }

fun ends_with (text, end)
  {
    text = String(text);
    end = String(end);
    start = text.Length() - end.Length();
    if (start < 0)
      return 0;
    return text.SubString(start, text.Length()) == end;
  }

/* The prompt without the ": " at its end. The installer names an encrypted
   system disk astraos-root. */
fun prompt_text (text)
  {
    text = String(text);
    length = text.Length();
    while (length > 0 && (text.CharAt(length - 1) == " " || text.CharAt(length - 1) == ":"))
      length--;
    text = text.SubString(0, length);
    if (ends_with(text, "disk astraos-root"))
      return "Enter the disk password";
    return text;
  }

fun dialog_setup ()
  {
    global.dialog.prompt = Sprite();
    global.dialog.entry_image = Image("entry" + suffix + ".png");
    global.dialog.entry = Sprite();
    show_centred(dialog.entry, dialog.entry_image, entry_y);
    global.dialog.bullet_image = Image("bullet" + suffix + ".png");
    global.dialog.step = dialog.bullet_image.GetWidth() + 6 * scale;
    # Longer passwords fill the field.
    global.dialog.room = Math.Int((dialog.entry_image.GetWidth() - 32 * scale + 6 * scale) / dialog.step);
  }

fun dialog_opacity (opacity)
  {
    dialog.prompt.SetOpacity(opacity);
    dialog.entry.SetOpacity(opacity);
    for (index = 0; dialog.bullet[index]; index++)
      dialog.bullet[index].SetOpacity(opacity);
  }

fun display_normal_callback ()
  {
    global.status = "normal";
    if (global.dialog)
      dialog_opacity(0);
    track.sprite.SetOpacity(1);
    if (global.bar_progress > 0.005)
      fill.sprite.SetOpacity(1);
    else
      fill.sprite.SetOpacity(0);
  }

fun display_password_callback (prompt, bullets)
  {
    global.status = "password";
    # The bar steps aside while the user types the disk password.
    track.sprite.SetOpacity(0);
    fill.sprite.SetOpacity(0);
    if (!global.dialog)
      dialog_setup();
    dialog.entry.SetOpacity(1);
    show_centred(dialog.prompt, text_image(prompt_text(prompt), 0.75), prompt_y);
    if (bullets > 0)
      message_sprite.SetOpacity(0);
    for (index = 0; dialog.bullet[index] || (index < bullets && index < dialog.room); index++)
      {
        if (!dialog.bullet[index])
          {
            global.dialog.bullet[index] = Sprite(dialog.bullet_image);
            dialog.bullet[index].SetPosition(dialog.entry.GetX() + 16 * scale + index * dialog.step,
                                             entry_y + dialog.entry_image.GetHeight() / 2 - dialog.bullet_image.GetHeight() / 2,
                                             10001);
          }
        if (index < bullets)
          dialog.bullet[index].SetOpacity(1);
        else
          dialog.bullet[index].SetOpacity(0);
      }
  }

Plymouth.SetDisplayNormalFunction(display_normal_callback);
Plymouth.SetDisplayPasswordFunction(display_password_callback);

/* ---- Real boot progress (connected to the actual boot sequence) ----
    Plymouth reports an estimate of the real progress; the bar only moves
    forward (monotonic) so it never visually jumps backwards. */
fun progress_callback (duration, progress)
  {
    if (progress > global.bar_progress)
      global.bar_progress = progress;
    if (global.bar_progress > 0.005)
      bar_update(Math.Int(bar_width * global.bar_progress));
  }

Plymouth.SetBootProgressFunction(progress_callback);

/* ---- Quit ---- */
fun quit_callback ()
{
}

Plymouth.SetQuitFunction(quit_callback);

/* ---- Messages ---- */
message_sprite = Sprite();

fun message_callback (text)
{
  # What the initramfs says about an encrypted disk, for people.
  if (ends_with(text, ": set up successfully"))
    text = "";
  if (ends_with(text, "bad password or options?"))
    text = "Incorrect password";
  if (text == "")
    message_sprite.SetOpacity(0);
  else
    show_centred(message_sprite, text_image(text, 0.75), message_y);
}

Plymouth.SetMessageFunction(message_callback);
PLEOF

# ============================================================
# 5) LA DOCUMENTATION DU THEME
# ============================================================
cat > "$THEME_DIR/README.md" <<'PLEOF'
# AstraOS Plymouth Theme (`astraos-logo`)

The AstraOS boot splash: the official "AstraOS" boot logo
(`astraos-boot.png`, background `#1e1e1e`) centred on a matching flat
background, with a real boot progress bar (indigo `#818cf8`) driven by
Plymouth's boot progress. A password dialog is shown for encrypted disks.

Derived from the Cutefish `cutefish-logo` script (GPL-2.0+, original
script by Charlie Brej). The upstream Cutefish themes in this repository
are left untouched; this theme is additive. The password-dialog assets
(`entry*.png`, `bullet*.png`) are duplicated from the upstream Cutefish
theme so the encrypted-disk prompt works out of the box.

## Install (on a running AstraOS system)

    sudo cp -r plymouth-theme/astraos-logo /usr/share/plymouth/themes/
    sudo plymouth-set-default-theme astraos-logo
    sudo update-initramfs -u

Part of AstraOS ISO 1 (boot branding).
PLEOF

# ============================================================
# 6) VERIFICATION AVANT COMMIT
# ============================================================
echo "== Verification des fichiers =="
for f in astraos-logo.plymouth astraos-logo.script README.md astraos-boot.png progress-track.png progress-fill.png entry.png entry-2x.png bullet.png bullet-2x.png; do
  if [ ! -s "$THEME_DIR/$f" ]; then
    echo "ERREUR : $f est vide ou manquant."; exit 1
  fi
done
grep -q "Plymouth.SetBootProgressFunction" "$THEME_DIR/astraos-logo.script" || { echo "ERREUR : barre de progression absente du script."; exit 1; }
grep -q "ModuleName=script" "$THEME_DIR/astraos-logo.plymouth" || { echo "ERREUR : fichier .plymouth incomplet."; exit 1; }
echo "Tous les fichiers du theme sont la."

# ============================================================
# 7) COMMIT + PUSH (message anglais, convention du depot)
# ============================================================
git add "$THEME_DIR"
if [ -f logo-boot.png ]; then
  git add logo-boot.png
fi
if git diff --cached --quiet; then
  echo "Rien de nouveau a committer."
else
  if git cat-file -e "HEAD:$THEME_DIR/astraos-logo.script" 2>/dev/null; then
    git commit -m "feat: redesign boot splash with official logo and boot progress"
  else
    git commit -m "feat: add AstraOS boot splash (official logo + boot progress)"
  fi
fi

echo "== Envoi vers GitHub =="
git push origin main
echo ""
echo "== TERMINE =="
git log --oneline -1
echo "Theme de demarrage : plymouth-theme/astraos-logo/"
echo "  - fond #1e1e1e identique au logo officiel"
echo "  - barre de progression reelle (connectee au boot)"
echo "  - dialogue mot de passe (disque chiffre) pret"
echo "Les fichiers Cutefish n'ont pas ete touches."