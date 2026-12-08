# c-search-engine

A full-text search engine written from scratch in C11, with no dependencies beyond the C
standard library and POSIX. It builds a positional inverted index over a folder of text
files, ranks results with BM25, supports exact-phrase, AND, OR and NOT queries, and saves the
index to a compact binary file that loads in milliseconds.

**Live demo:** https://tyalcin-ucsc.github.io/c-search-engine/ — the same C code compiled to
WebAssembly, searching 18,846 posts entirely in your browser. It also runs as a multithreaded
HTTP/JSON service, packaged with Docker.

```
$ ./build/cse search build/news.idx '"space shuttle" launch -russian' -k 3
24 matching documents (0.02 ms)
 1. [21.71] Re: Single Launch Space Station
 2. [21.65] How can you see the launch of the Space Shuttle ?
 3. [20.90] Weekly reminder for Frequently Asked Questions list
```

## Performance

Measured on the [20 Newsgroups](http://qwone.com/~jason/20Newsgroups/) corpus: 18,846 Usenet
posts, 35.9 MB of text. Apple M-series laptop, `-O2`, median of three runs.

| | |
|---|---|
| Index build | 0.9 s (18,846 docs, 163,865 unique terms, 3.7 M word positions) |
| Index file | 12.7 MB, 35% of the raw text, positions included |
| Index load | 38 ms |
| Query latency (30 mixed queries × 50 rounds) | median 6 µs, p99 0.07 ms, max 0.1 ms |
| Peak memory while building | 108 MB |
| Memory errors / leaks | 0 (AddressSanitizer, UBSan, Valgrind, macOS `leaks`) |
| HTTP API throughput | 27,000 requests/s at 16 concurrent clients, p99 ≤ 1 ms, 0 failed (ApacheBench, 20,000 requests, 4 worker threads, localhost) |

Reproduce with `make data && make && ./build/cse index data/20news build/news.idx && ./build/cse bench build/news.idx bench/queries.txt`.

## Query language

| Query | Meaning |
|---|---|
| `shuttle launch` | both words (AND) |
| `"space shuttle"` | exact phrase, in order |
| `hockey -playoffs` | first word, not the second |
| `"clipper chip" -nsa` | phrase without a word |
| `encryption OR clipper chip` | either side (OR has the lowest precedence) |

Matching is case-insensitive. Common English stopwords are skipped both when indexing and
when querying, so `"over the lazy"` matches "over the lazy" as the phrase `over lazy`.

## How it works

```
files ──► tokenizer ──► inverted index (hash map: term → positional postings) ──► BM25 + top-k heap
                                      │
                                      └──► binary index file (delta + varint encoded)
```

- **Tokenizer** (`src/tokenize.c`): splits text into lowercase alphanumeric tokens, drops
  stopwords and over-long tokens (encoded attachments), and numbers the kept tokens so phrases
  can be checked by position.
- **Hash map** (`src/hashmap.c`): open addressing with linear probing and FNV-1a hashing;
  doubles at 70% load. Maps each term to its postings list.
- **Positional postings** (`src/index.c`): for each term, the sorted list of documents that
  contain it, the term frequency in each, and every position. Documents are added in order, so
  postings stay sorted without a sort step.
- **Queries** (`src/query.c`): each OR clause intersects the document lists of its words,
  starting from the rarest word so intermediate results stay small; phrases are verified by
  binary-searching positions; NOT terms are subtracted; clauses are merged with a sorted union.
  All set operations are linear merges over sorted arrays.
- **Ranking**: Okapi BM25 (k1 = 1.2, b = 0.75), the scoring function behind Lucene and
  Elasticsearch, summed over the positive query terms. A min-heap keeps the top k results, so
  ranking 1,000 matches does not sort all 1,000.
- **Storage** (`src/store.c`): the index is written once as a single buffer. Document ids and
  positions are delta-encoded and stored as LEB128 varints, so most numbers take one byte.
  The loader validates every length, id and varint and rejects a truncated or corrupted file
  instead of reading past the buffer (the tests cut the file at every byte offset to check this).

## HTTP API

```
./build/cse serve build/news.idx 8080 4      # port, worker threads
curl 'localhost:8080/search?q=%22space+shuttle%22+launch&k=3'
curl 'localhost:8080/health'
```

```json
{"query":"\"space shuttle\" launch","total":60,"ms":0.041,"results":[
  {"rank":1,"score":21.714,"title":"Re: Single Launch Space Station","path":"…/sci.space/61525"}, …]}
```

The server (`src/server.c`) uses POSIX sockets and a fixed pool of worker threads that all
`accept()` on one listening socket. The index is read-only after loading, so the threads share
it without locks. Requests are size-limited, time out after 5 s, and `k` is clamped to 100.

## Docker

```
docker build -t c-search-engine .   # compiles the engine and builds the index inside the image
docker run -p 8080:8080 c-search-engine
```

A two-stage build: the first stage compiles and indexes the corpus, the runtime image holds only
the binary and the index file and runs as an unprivileged user. CI builds the image and checks
the API inside the running container on every push.

## WebAssembly demo

`make wasm` compiles the engine with Emscripten (`src/wasm.c` exposes load and search to
JavaScript). The page in `web/` downloads the index file, writes it into Emscripten's in-memory
file system and calls the C search function for every query. A GitHub Actions workflow builds
the index and the WebAssembly module and publishes the page to GitHub Pages.

## Build and test

```
make            # builds ./build/cse
make test       # unit tests: varints, hash map, tokenizer, set ops, queries, BM25, storage, HTTP
make sanitize   # the same tests with AddressSanitizer + UndefinedBehaviorSanitizer
make data       # downloads the 20 Newsgroups corpus into data/
```

CI runs the tests with gcc and clang, under the sanitizers and under Valgrind, and builds and
smoke-tests the Docker image.

## Usage

```
cse index  <dir> <out.idx>              build an index from every file under dir
cse search <file.idx> <query> [-k N]    print the top N results (default 10)
cse repl   <file.idx>                   interactive search
cse bench  <file.idx> <queries.txt>     query latency statistics
cse serve  <file.idx> [port] [threads]  HTTP/JSON API
```

Files with a Usenet/e-mail header block are recognized: the `Subject:` line becomes the result
title and is indexed with the body, and the other headers (addresses, routing) are not indexed.

## Limits

- The whole index is held in memory; it is built in one pass and not updated incrementally.
- No stemming: `fox` and `foxes` are different words.
- Every integer in the index file is a varint, so index files are portable between machines.

Author: Tarık Yalçın
