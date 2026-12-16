#!/usr/bin/env python3
"""Train the glove's letter classifier and export it for the Pico.

    python3 tools/glove_ml/train.py --people alex      # the current model
    python3 tools/glove_ml/train.py                    # everyone in data/

1. Loads tools/glove_ml/data/*.csv (recorded with collect.py).
2. Tests a random forest on data it was not trained on and prints the
   accuracy per letter and the letters it mixes up.
3. Trains the forest on all the data and writes
   src/recognition/trained_model_data.h. Rebuild and flash the firmware.
"""
import argparse
import csv
import glob
import os
import sys
from collections import Counter

import numpy as np
from sklearn.ensemble import RandomForestClassifier

HERE = os.path.dirname(os.path.abspath(__file__))
MODEL_H = os.path.join(HERE, "..", "..", "src", "recognition", "trained_model_data.h")
# The same 8 features the firmware classifies (build_features() in app_state_machine.c).
FEATURES = ["filt_thumb", "filt_index", "filt_middle", "filt_ring", "filt_pinky", "grav_x", "grav_y", "grav_z"]
REST = "_"
SKIP_S = 0.4   # ignore the start of each take (still getting into the pose)
FOREST = dict(n_estimators=30, max_depth=9, min_samples_leaf=4, max_features="sqrt",
              class_weight="balanced", random_state=0)


def load(people, exclude):
    rows = []
    for path in sorted(glob.glob(os.path.join(HERE, "data", "*.csv"))):
        with open(path) as f:
            for r in csv.DictReader(f):
                if float(r["t"]) >= SKIP_S and r["label"] not in exclude and (not people or r["person"] in people):
                    rows.append(r)
    if not rows:
        sys.exit("No data - record some with collect.py (or check --people).")
    X = np.array([[int(r[c]) for c in FEATURES] for r in rows])
    y = np.array([r["label"] for r in rows])
    print(f"{len(rows)} samples, classes: {' '.join(sorted(set(y)))}")
    return X, y, rows


def predict(forest, X):
    """Exactly what the Pico does: every tree votes, most votes wins
    (a tie goes to the class that comes first, like gesture_classifier.c)."""
    votes = np.zeros((len(X), len(forest.classes_)), dtype=int)
    for tree in forest.estimators_:
        votes[np.arange(len(X)), tree.predict(X).astype(int)] += 1
    return forest.classes_[votes.argmax(1)]


def test(X, y, rows):
    """Several people: train without one person, test on them (= a new hand).
    One person: train on the first 60 % of every take, test on the last 40 %
    (optimistic - same session - but shows which letters are weak)."""
    person = np.array([r["person"] for r in rows])
    if len(set(person)) > 1:
        splits = [(person != p, person == p) for p in sorted(set(person))]
        print("Test: train without each person, test on that person")
    else:
        take = [(r["session"], r["label"]) for r in rows]
        t = np.array([float(r["t"]) for r in rows])
        take_len = {k: max(tt for kk, tt in zip(take, t) if kk == k) for k in set(take)}
        late = np.array([tt >= 0.6 * take_len[k] for k, tt in zip(take, t)])
        splits = [(~late, late)]
        print("Test: train on the first 60 % of every take, test on the last 40 %")

    true, pred = [], []
    for train_rows, test_rows in splits:
        forest = RandomForestClassifier(**FOREST).fit(X[train_rows], y[train_rows])
        true += list(y[test_rows])
        pred += list(predict(forest, X[test_rows]))
    true, pred = np.array(true), np.array(pred)

    letters = true != REST
    print(f"  letters right: {np.mean(true[letters] == pred[letters]) * 100:.1f} %")
    if (~letters).any():
        print(f"  'not a letter' read as a letter: {np.mean(pred[~letters] != REST) * 100:.1f} %")
    print("  per letter: " + "  ".join(f"{c}:{np.mean(pred[true == c] == c) * 100:.0f}"
                                      for c in sorted(set(true) - {REST})))
    mixed = Counter((a, b) for a, b in zip(true, pred) if a != b and a != REST)
    if mixed:
        print("  mixed up (true -> read as): " + ", ".join(f"{a}->{b} x{n}" for (a, b), n in mixed.most_common(6)))


def export(forest, path):
    """Flattens every tree into shared arrays; node n is a question
    "feature[n] <= threshold[n]?" (go to left[n] / right[n]) or a leaf
    (feature -1) that names a class."""
    feature, threshold, left, right, leaf, roots = [], [], [], [], [], []
    for tree in forest.estimators_:
        t, base = tree.tree_, len(feature)
        roots.append(base)
        for n in range(t.node_count):
            is_leaf = t.children_left[n] == -1
            feature.append(-1 if is_leaf else int(t.feature[n]))
            # Features are whole numbers, so "x <= 127.5" is the same as "x <= 127".
            threshold.append(0 if is_leaf else int(np.floor(t.threshold[n])))
            left.append(0 if is_leaf else base + int(t.children_left[n]))
            right.append(0 if is_leaf else base + int(t.children_right[n]))
            leaf.append(int(np.argmax(t.value[n][0])) if is_leaf else 0)

    def array(ctype, name, values):
        values = [str(v) for v in values]
        lines = [", ".join(values[i:i + 20]) for i in range(0, len(values), 20)]
        return f"static const {ctype} {name}[] = {{\n    " + ",\n    ".join(lines) + "\n};\n"

    classes = "".join(forest.classes_)
    with open(path, "w") as f:
        f.write("// trained_model_data.h - GENERATED by tools/glove_ml/train.py. Do not edit.\n"
                f"// {len(roots)} trees, {len(feature)} nodes, classes {classes}\n"
                "#ifndef TRAINED_MODEL_DATA_H\n#define TRAINED_MODEL_DATA_H\n\n#include <stdint.h>\n\n"
                f"#define MODEL_NUM_CLASSES {len(classes)}\n"
                f"#define MODEL_NUM_TREES   {len(roots)}\n\n"
                f'static const char MODEL_CLASSES[MODEL_NUM_CLASSES + 1] = "{classes}";\n')
        f.write(array("uint16_t", "MODEL_TREE_ROOT", roots))
        f.write(array("int8_t", "MODEL_FEATURE", feature))
        f.write(array("uint8_t", "MODEL_THRESHOLD", threshold))
        f.write(array("uint16_t", "MODEL_LEFT", left))
        f.write(array("uint16_t", "MODEL_RIGHT", right))
        f.write(array("uint8_t", "MODEL_LEAF_CLASS", leaf))
        f.write("\n#endif\n")
    print(f"Wrote {os.path.normpath(path)} ({len(roots)} trees, {len(feature)} nodes). Rebuild and flash.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--people", help="comma-separated, e.g. alex (default: everyone)")
    ap.add_argument("--exclude", default="S", help="letters the glove should never type (default S)")
    ap.add_argument("--no-export", action="store_true", help="only test, keep the current model")
    args = ap.parse_args()

    X, y, rows = load(set(args.people.split(",")) if args.people else None, args.exclude.upper())
    test(X, y, rows)
    if not args.no_export:
        export(RandomForestClassifier(**FOREST).fit(X, y), MODEL_H)


if __name__ == "__main__":
    main()
