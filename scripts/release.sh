#!/usr/bin/env bash
set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
GITHUB_REPO="7pxvr/Cuewire"
AUR_DIR="${REPO_ROOT}/aur"

NOTES_TEXT=""
NOTES_FILE=""
SKIP_GITHUB=false
SKIP_AUR=false
AUR_ONLY=false
DRY_RUN=false
RAW_VERSION=""

usage() {
  cat <<'EOF'
Usage: ./scripts/release.sh <version> [options]

Cut a Cuewire release, build & verify the Arch package, publish the GitHub
release, and sync both AUR packages (cuewire and cuewire-bin).

Arguments:
  <version>            Semantic version (e.g. 0.3.4 or v0.3.4)

Options:
  --notes TEXT         Custom release notes string
  --notes-file FILE    Read release notes from FILE
  --skip-github        Build/tag locally without pushing GitHub release or AUR
  --skip-aur           Publish GitHub release without pushing AUR updates
  --aur-only           Sync AUR packages for an existing GitHub release <version>
  --dry-run            Run preflight checks and print planned steps without writing
  -h, --help           Show this help message
EOF
}

log() {
  printf '\n==> %s\n' "$*"
}

die() {
  printf 'error: %s\n' "$*" >&2
  exit 1
}

require_cmd() {
  command -v "$1" >/dev/null 2>&1 || die "missing required command: $1"
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --notes)
      [[ $# -ge 2 ]] || die "--notes requires an argument"
      NOTES_TEXT="$2"
      shift 2
      ;;
    --notes-file)
      [[ $# -ge 2 ]] || die "--notes-file requires an argument"
      NOTES_FILE="$2"
      shift 2
      ;;
    --skip-github)
      SKIP_GITHUB=true
      shift
      ;;
    --skip-aur)
      SKIP_AUR=true
      shift
      ;;
    --aur-only)
      AUR_ONLY=true
      shift
      ;;
    --dry-run)
      DRY_RUN=true
      shift
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    -*)
      die "unknown option: $1"
      ;;
    *)
      if [[ -n "$RAW_VERSION" ]]; then
        die "unexpected extra positional argument: $1"
      fi
      RAW_VERSION="$1"
      shift
      ;;
  esac
done

[[ -n "$RAW_VERSION" ]] || {
  usage >&2
  exit 1
}

if [[ -n "$NOTES_TEXT" && -n "$NOTES_FILE" ]]; then
  die "cannot combine --notes and --notes-file"
fi

if [[ -n "$NOTES_FILE" && ! -f "$NOTES_FILE" ]]; then
  die "notes file not found: $NOTES_FILE"
fi

VERSION="${RAW_VERSION#v}"
if [[ ! "$VERSION" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
  die "invalid version '$RAW_VERSION' (expected X.Y.Z)"
fi

if [[ "$AUR_ONLY" == true && "$SKIP_AUR" == true ]]; then
  die "cannot combine --aur-only and --skip-aur"
fi

log "Running preflight checks for Cuewire ${VERSION}"

for cmd in git cmake ninja makepkg sha256sum curl strings; do
  require_cmd "$cmd"
done

if [[ "$SKIP_GITHUB" == false ]]; then
  require_cmd gh
  gh auth status >/dev/null 2>&1 || die "GitHub CLI (gh) is not authenticated"
fi

if [[ "$SKIP_AUR" == false ]]; then
  require_cmd ssh
  ssh -o BatchMode=yes aur@aur.archlinux.org help >/dev/null 2>&1 || \
    die "AUR SSH authentication failed (check ~/.ssh/aur_ed25519)"
fi

if [[ "$AUR_ONLY" == false ]]; then
  CURRENT_BRANCH="$(git -C "$REPO_ROOT" rev-parse --abbrev-ref HEAD)"
  [[ "$CURRENT_BRANCH" == "master" ]] || \
    die "must release from 'master' branch (currently on '$CURRENT_BRANCH')"

  if [[ -n "$(git -C "$REPO_ROOT" status --porcelain)" ]]; then
    die "git working tree is not clean in $REPO_ROOT"
  fi

  if git -C "$REPO_ROOT" rev-parse -q --verify "refs/tags/${VERSION}" >/dev/null; then
    die "tag '${VERSION}' already exists locally"
  fi

  if git -C "$REPO_ROOT" ls-remote --exit-code --tags origin "refs/tags/${VERSION}" >/dev/null 2>&1; then
    die "tag '${VERSION}' already exists on origin"
  fi
fi

for pkg in cuewire cuewire-bin; do
  if [[ -d "${AUR_DIR}/${pkg}/.git" ]]; then
    if [[ -n "$(git -C "${AUR_DIR}/${pkg}" status --porcelain)" ]]; then
      die "AUR repo '${AUR_DIR}/${pkg}' has uncommitted changes"
    fi
  fi
done

PREV_TAG="$(git -C "$REPO_ROOT" describe --tags --abbrev=0 2>/dev/null || true)"
PKG_NAME="cuewire-${VERSION}-1-x86_64.pkg.tar.zst"
RELEASE_URL="https://github.com/${GITHUB_REPO}/releases/download/${VERSION}/${PKG_NAME}"

if [[ "$DRY_RUN" == true ]]; then
  log "Dry run summary (no changes written)"
  echo "  Repository root : ${REPO_ROOT}"
  echo "  Previous tag    : ${PREV_TAG:-<none>}"
  echo "  Target version  : ${VERSION}"
  if [[ "$AUR_ONLY" == false ]]; then
    echo "  1. Bump CMakeLists.txt & deployment/pacman/PKGBUILD to ${VERSION}"
    echo "  2. Verify Release build in ${REPO_ROOT}/build"
    echo "  3. Commit 'chore(release): release ${VERSION}' and tag '${VERSION}'"
    echo "  4. Build & verify ${PKG_NAME} via makepkg in temp directory"
    echo "  5. Rebuild ${REPO_ROOT}/build with embedded version ${VERSION}"
    if [[ "$SKIP_GITHUB" == false ]]; then
      echo "  6. Push master + tag '${VERSION}' and publish GitHub Release (${GITHUB_REPO})"
    else
      echo "  6. [skipped] Push & GitHub Release (--skip-github)"
    fi
  else
    echo "  1. Download ${RELEASE_URL} and compute SHA-256 (--aur-only)"
  fi
  if [[ "$SKIP_AUR" == false && ( "$SKIP_GITHUB" == false || "$AUR_ONLY" == true ) ]]; then
    echo "  7. Sync AUR repos under ${AUR_DIR}/{cuewire,cuewire-bin} and push master"
  else
    echo "  7. [skipped] AUR sync"
  fi
  exit 0
fi

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT

PKG_FILE=""
PKG_SHA256=""

if [[ "$AUR_ONLY" == false ]]; then
  log "Bumping version to ${VERSION} in CMakeLists.txt and deployment/pacman/PKGBUILD"
  sed -i -E \
    -e "s/^project\(cuewire VERSION [0-9]+\.[0-9]+\.[0-9]+/project(cuewire VERSION ${VERSION}/" \
    -e "s/^set\(FULL_VERSION_STRING \"[0-9]+\.[0-9]+\.[0-9]+\"/set(FULL_VERSION_STRING \"${VERSION}\"/" \
    "${REPO_ROOT}/CMakeLists.txt"

  sed -i -E \
    -e "s/^pkgver=.*/pkgver=${VERSION}/" \
    -e "s/^pkgrel=.*/pkgrel=1/" \
    "${REPO_ROOT}/deployment/pacman/PKGBUILD"

  log "Verifying clean CMake Release build"
  cmake -S "$REPO_ROOT" -B "${REPO_ROOT}/build" -DCMAKE_BUILD_TYPE=Release
  cmake --build "${REPO_ROOT}/build" -j"$(nproc)"

  log "Committing release bump and creating tag ${VERSION}"
  git -C "$REPO_ROOT" add CMakeLists.txt deployment/pacman/PKGBUILD
  git -C "$REPO_ROOT" commit -m "chore(release): release ${VERSION}"
  git -C "$REPO_ROOT" tag -a "$VERSION" -m "Cuewire ${VERSION}"

  log "Building Arch package ${PKG_NAME} in clean temporary directory"
  PKGBUILD_WORK="${TMP_DIR}/pkgbuild"
  mkdir -p "$PKGBUILD_WORK"
  cp "${REPO_ROOT}/deployment/pacman/PKGBUILD" "${PKGBUILD_WORK}/PKGBUILD"
  (
    cd "$PKGBUILD_WORK"
    SOUNDUX_SOURCE_DIR="$REPO_ROOT" makepkg --noconfirm --cleanbuild
  )

  PKG_FILE="${PKGBUILD_WORK}/${PKG_NAME}"
  [[ -f "$PKG_FILE" ]] || die "expected package not found: $PKG_FILE"

  if ! grep -Fxq "$VERSION" < <(strings "${PKGBUILD_WORK}/pkg/cuewire/opt/cuewire/cuewire"); then
    die "packaged binary did not embed version string '${VERSION}'"
  fi

  PKG_SHA256="$(sha256sum "$PKG_FILE" | awk '{print $1}')"
  log "Verified packaged binary version ${VERSION} (sha256: ${PKG_SHA256})"

  log "Refreshing local build directory with tag ${VERSION}"
  cmake -S "$REPO_ROOT" -B "${REPO_ROOT}/build" -DCMAKE_BUILD_TYPE=Release
  cmake --build "${REPO_ROOT}/build" -j"$(nproc)"

  if [[ "$SKIP_GITHUB" == false ]]; then
    GENERATED_NOTES="${TMP_DIR}/RELEASE_NOTES.md"
    if [[ -n "$NOTES_FILE" ]]; then
      cp "$NOTES_FILE" "$GENERATED_NOTES"
    elif [[ -n "$NOTES_TEXT" ]]; then
      printf '%s\n' "$NOTES_TEXT" > "$GENERATED_NOTES"
    else
      {
        echo "### Changes"
        if [[ -n "$PREV_TAG" ]]; then
          git -C "$REPO_ROOT" log "${PREV_TAG}..HEAD^" --pretty=format:'- %s (%h)'
        else
          git -C "$REPO_ROOT" log -n 20 --pretty=format:'- %s (%h)'
        fi
        echo ""
        echo ""
        echo "### Arch Linux Install"
        echo '```bash'
        echo "sudo pacman -U ${PKG_NAME}"
        echo '```'
      } > "$GENERATED_NOTES"
    fi

    log "Pushing master and tag ${VERSION} to GitHub"
    git -C "$REPO_ROOT" push origin master
    git -C "$REPO_ROOT" push origin "$VERSION"

    log "Publishing GitHub Release ${VERSION}"
    gh release create "$VERSION" "$PKG_FILE" \
      --repo "$GITHUB_REPO" \
      --title "Cuewire ${VERSION}" \
      --notes-file "$GENERATED_NOTES"
  fi
else
  log "Downloading ${PKG_NAME} from GitHub Release ${VERSION}"
  PKG_FILE="${TMP_DIR}/${PKG_NAME}"
  curl -fL "$RELEASE_URL" -o "$PKG_FILE"
  PKG_SHA256="$(sha256sum "$PKG_FILE" | awk '{print $1}')"
  log "Downloaded package SHA-256: ${PKG_SHA256}"
fi

if [[ "$SKIP_AUR" == false && ( "$SKIP_GITHUB" == false || "$AUR_ONLY" == true ) ]]; then
  mkdir -p "$AUR_DIR"
  for pkg in cuewire cuewire-bin; do
    AUR_PKG_DIR="${AUR_DIR}/${pkg}"
    if [[ ! -d "${AUR_PKG_DIR}/.git" ]]; then
      log "Cloning ${pkg} AUR repository into ${AUR_PKG_DIR}"
      git clone "ssh://aur@aur.archlinux.org/${pkg}.git" "$AUR_PKG_DIR"
      git -C "$AUR_PKG_DIR" checkout -B master
    else
      log "Pulling latest ${pkg} AUR master"
      git -C "$AUR_PKG_DIR" pull --rebase origin master
    fi

    [[ -f "${AUR_PKG_DIR}/PKGBUILD" ]] || die "missing ${AUR_PKG_DIR}/PKGBUILD"

    sed -i -E \
      -e "s/^pkgver=.*/pkgver=${VERSION}/" \
      -e "s/^pkgrel=.*/pkgrel=1/" \
      "${AUR_PKG_DIR}/PKGBUILD"

    if [[ "$pkg" == "cuewire-bin" ]]; then
      sed -i -E \
        -e "s/^sha256sums=\('.*'\)/sha256sums=('${PKG_SHA256}')/" \
        "${AUR_PKG_DIR}/PKGBUILD"
    fi

    (
      cd "$AUR_PKG_DIR"
      makepkg --printsrcinfo > .SRCINFO
    )

    git -C "$AUR_PKG_DIR" add PKGBUILD .SRCINFO
    if ! git -C "$AUR_PKG_DIR" diff --cached --quiet; then
      git -C "$AUR_PKG_DIR" commit -m "Update to ${VERSION}-1"
      git -C "$AUR_PKG_DIR" push -u origin master
      log "Pushed ${pkg} ${VERSION}-1 to AUR"
    else
      log "No changes to push for ${pkg}"
    fi
  done
fi

log "Done! Cuewire ${VERSION} release workflow finished."
