# Stage 1: compile the engine and build the index from the 20 Newsgroups corpus.
FROM debian:bookworm-slim AS build
RUN apt-get update \
 && apt-get install -y --no-install-recommends build-essential curl ca-certificates \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN make && ./scripts/get_data.sh && ./build/cse index data/20news /src/news.idx

# Stage 2: a small runtime image with only the binary and the index file.
FROM debian:bookworm-slim
COPY --from=build /src/build/cse /usr/local/bin/cse
COPY --from=build /src/news.idx /data/news.idx
EXPOSE 8080
USER nobody
CMD ["cse", "serve", "/data/news.idx", "8080", "4"]
