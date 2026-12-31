"""Build the offline GoTo catalog from unfiltered OpenNGC and HYG CSV files."""
import argparse
import csv
import re
from pathlib import Path


def sexagesimal(text):
    sign = -1 if text.startswith("-") else 1
    major, minute, seconds = map(float, text.lstrip("+-").split(":"))
    return sign * (major + minute / 60 + seconds / 3600)


def identifier(name):
    return re.sub(r"^(NGC|IC|M|C|B)0+(?=[0-9])", r"\1", name)


def deep_sky(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        for row in csv.DictReader(stream, delimiter=";"):
            name = identifier(row["Name"])
            aliases = [identifier(item) for item in (row["NGC"] + "," + row["IC"]).split(",") if item]
            if row["M"]:
                aliases.insert(0, "M" + str(int(row["M"])))
            aliases.extend(row["Identifiers"].split(","))
            coordinates = (("", "") if not row["RA"] or not row["Dec"] else
                           (f'{15 * sexagesimal(row["RA"]):.8f}', f'{sexagesimal(row["Dec"]):.8f}'))
            yield name, row["Common names"], ",".join(filter(None, aliases)), row["Type"], *coordinates


def stars(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        for row in csv.DictReader(stream):
            # HYG row zero is the Sun. Its coordinates are not a fixed GoTo target.
            if row["id"] == "0":
                continue
            aliases = [prefix + row[field] for prefix, field in
                       [("HIP", "hip"), ("HD", "hd"), ("HR", "hr")] if row[field]]
            aliases.extend(value for value in (row["bf"], row["gl"]) if value)
            name = "HYG" + row["id"]
            coordinates = (("", "") if not row["ra"] or not row["dec"] else
                           (f'{15 * float(row["ra"]):.8f}', f'{float(row["dec"]):.8f}'))
            yield name, row["proper"], ",".join(aliases), "Star", *coordinates


def catalog_order(record):
    name, _, aliases, object_type, *_ = record
    messier = re.match(r"M([0-9]+)(?:,|$)", name) or re.match(r"M([0-9]+)(?:,|$)", aliases)
    if messier:
        return 0, int(messier.group(1)), name
    if object_type == "Star":
        return 2, int(name[3:]), name
    match = re.match(r"(NGC|IC)([0-9]+)", name)
    if match:
        return 1, int(match.group(2)) + (10000 if match.group(1) == "IC" else 0), name
    return 1, 20000, name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("ngc", "addendum", "hyg", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    args.output.parent.mkdir(parents=True, exist_ok=True)
    records = [*deep_sky(args.ngc), *deep_sky(args.addendum), *stars(args.hyg)]
    assert len(records) > 130000, "Incomplete input catalog"
    records.sort(key=catalog_order)
    with args.output.open("w", encoding="utf-8", newline="") as stream:
        for record in records:
            stream.write("\t".join(field.strip().replace("\t", " ").replace("\n", " ") for field in record) + "\n")
    print(f"{len(records)} catalog entries")


if __name__ == "__main__":
    main()
