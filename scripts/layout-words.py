import argparse
import collections
import math
import re
import struct
from pathlib import Path

LATIN = "`qwertyuiop[]asdfghjkl;'zxcvbnm,."
CYRILLIC = "ёйцукенгшщзхъфывапролджэячсмитьбю"
SIZE = 34


def expand(base):
    source = base.with_suffix(".aff").read_text("utf-8")
    rules = collections.defaultdict(list)
    for line in source.splitlines():
        part = line.split()
        if len(part) < 5 or part[0] not in ("SFX", "PFX"):
            continue
        strip = "" if part[2] == "0" else part[2]
        add = part[3].split("/")[0]
        shape = f"(?:{part[4]})$" if part[0] == "SFX" else f"^(?:{part[4]})"
        rules[part[1]].append((part[0], strip, "" if add == "0" else add, re.compile(shape)))
    words = set()
    for line in base.with_suffix(".dic").read_text("utf-8").splitlines()[1:]:
        word, _, flags = line.partition("/")
        word = word.strip()
        words.add(word)
        for flag in flags.split()[0] if flags.split() else "":
            for kind, strip, add, shape in rules.get(flag, ()):
                if not shape.search(word):
                    continue
                if kind == "SFX" and word.endswith(strip):
                    words.add(word[: len(word) - len(strip)] + add)
                elif kind == "PFX" and word.startswith(strip):
                    words.add(add + word[len(strip):])
    return words


def russian(words):
    kept = (w for w in words if re.fullmatch("[А-Яа-яЁё]+", w) and w[1:] == w[1:].lower() and len(w) > 2)
    return {w.lower().replace("ё", "е") for w in kept}


def english(words):
    return {w.lower() for w in words if re.fullmatch("[A-Za-z]+('[a-z]+)?", w)}


def index(letter):
    if letter == " ":
        return 0
    if letter == "'":
        return 27
    return ord(letter) - ord("a" if letter < "а" else "а") + 1


def graph(words):
    register, path, last = {}, [[{}, None]], ""

    def freeze(depth):
        while len(path) - 1 > depth:
            node, letter = path.pop()
            key = tuple(sorted(node.items()))
            path[-1][0][letter] = (path[-1][0][letter][0], register.setdefault(key, key))

    for word in sorted(words, key=lambda w: [index(c) for c in w]):
        common = 0
        while common < min(len(word), len(last)) and word[common] == last[common]:
            common += 1
        freeze(common)
        for place in range(common, len(word)):
            letter = index(word[place])
            path[-1][0][letter] = (place == len(word) - 1, ())
            path.append([{}, letter])
        last = word
    freeze(0)
    return path[0][0]


def pack(root):
    edges, places = [0], {}

    def store(items):
        if not items:
            return 0
        known = places.get(id(items))
        if known is not None:
            return known
        targets = [store(target) for _, (_, target) in items]
        start = len(edges)
        for place, ((letter, (final, _)), target) in enumerate(zip(items, targets)):
            edges.append(letter | final << 6 | (place == len(items) - 1) << 7 | target << 8)
        places[id(items)] = start
        return start

    return store(tuple(sorted(root.items()))), edges


def contains(edges, root, word):
    at = root
    for place, letter in enumerate(word):
        while at and edges[at] & 63 != index(letter) and not edges[at] & 128:
            at += 1
        if not at or edges[at] & 63 != index(letter):
            return False
        if place == len(word) - 1:
            return bool(edges[at] & 64)
        at = edges[at] >> 8
    return False


def triples(words):
    counts, pairs = collections.Counter(), collections.Counter()
    for word in words:
        codes = [0, 0, *map(index, word), 0]
        for a, b, c in zip(codes, codes[1:], codes[2:]):
            counts[a, b, c] += 1
            pairs[a, b] += 1
    return bytes(
        min(255, round(-16 * math.log((counts[a, b, c] + 0.05) / (pairs[a, b] + 0.05 * SIZE))))
        for a in range(SIZE) for b in range(SIZE) for c in range(SIZE)
    )


def main():
    parser = argparse.ArgumentParser(description="Build assets/layout-words.bin from the Hunspell dictionaries of LibreOffice")
    parser.add_argument("extensions", type=Path)
    parser.add_argument("output", type=Path)
    options = parser.parse_args()
    lists = [russian(expand(options.extensions / "dict-ru/ru_RU")), english(expand(options.extensions / "dict-en/en_US"))]
    header, body = [0x3157544D], b""
    for words in lists:
        root, edges = pack(graph(words))
        assert all(contains(edges, root, word) for word in words)
        header += [root, len(edges)]
        body += struct.pack(f"<{len(edges)}I", *edges)
    body += b"".join(map(triples, lists))
    options.output.write_bytes(struct.pack("<5I", *header) + body)
    print(*(len(words) for words in lists), options.output.stat().st_size)


if __name__ == "__main__":
    main()
