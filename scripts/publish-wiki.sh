#!/usr/bin/env bash
# Copies docs/wiki/*.md and docs/images/ to the GitHub wiki of this repository.
#
# The GitHub wiki must exist first: open the repository's Wiki tab once and save any first page
# (wikis need a public repository or a paid GitHub plan for private ones).
#
#   scripts/publish-wiki.sh            uses the "origin" remote
#   scripts/publish-wiki.sh <wiki-url> e.g. https://github.com/<owner>/<repo>.wiki.git
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WIKI_URL="${1:-$(git -C "$ROOT" remote get-url origin | sed 's/\.git$//').wiki.git}"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

git clone --quiet "$WIKI_URL" "$WORK/wiki"
find "$WORK/wiki" -mindepth 1 -maxdepth 1 ! -name .git -exec rm -rf {} +
mkdir -p "$WORK/wiki/images"
cp "$ROOT"/docs/images/*.png "$WORK/wiki/images/"

REPO_URL="${WIKI_URL%.wiki.git}"
# Repository links -> wiki links: Page.md -> Page, ../images/x.png -> images/x.png,
# other ../files -> the file on the default branch.
for f in "$ROOT"/docs/wiki/*.md; do
    sed -E -e 's#\]\(([A-Za-z0-9_-]+)\.md(\#[A-Za-z0-9_-]+)?\)#](\1\2)#g' \
           -e 's#\]\(\.\./images/#](images/#g' \
           -e "s#\\]\\(\\.\\./\\.\\./([A-Za-z0-9_./-]+)\\)#](${REPO_URL}/blob/HEAD/\\1)#g" \
           -e "s#\\]\\(\\.\\./([A-Za-z0-9_./-]+)\\)#](${REPO_URL}/blob/HEAD/docs/\\1)#g" \
           "$f" > "$WORK/wiki/$(basename "$f")"
done

# The wiki shows the author of every change: use the name set for this repository, not the one of the whole PC.
AUTHOR="${WIKI_AUTHOR:-$(git -C "$ROOT" config user.name)}"
EMAIL="${WIKI_EMAIL:-$(git -C "$ROOT" config user.email)}"

cd "$WORK/wiki"
git config user.name "$AUTHOR"
git config user.email "$EMAIL"
git add -A
if git diff --cached --quiet; then
    echo "Wiki already up to date."
    exit 0
fi
echo "Author: $AUTHOR <$EMAIL>"
git commit --quiet -m "Update documentation from docs/wiki ($(git -C "$ROOT" rev-parse --short HEAD))"
git push --quiet origin HEAD
echo "Wiki updated: ${REPO_URL}/wiki"
