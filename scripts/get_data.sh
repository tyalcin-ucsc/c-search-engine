#!/bin/sh
# Downloads the 20 Newsgroups "bydate" corpus (about 14 MB) into data/20news.
set -eu
cd "$(dirname "$0")/.."
mkdir -p data
if [ ! -f data/20news-bydate.tar.gz ]; then
    curl -fSL -o data/20news-bydate.tar.gz http://qwone.com/~jason/20Newsgroups/20news-bydate.tar.gz
fi
mkdir -p data/20news
tar -xzf data/20news-bydate.tar.gz -C data/20news
echo "extracted $(find data/20news -type f | wc -l | tr -d ' ') posts into data/20news"
