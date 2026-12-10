"""Collect public icon samples into an isolated directory (no launcher user data)."""

import argparse
import concurrent.futures
import hashlib
import json
from pathlib import Path
import urllib.parse
import urllib.request


USER_AGENT = "FantasyLauncher/1.0 (icon diagnostics)"


def get(url, accept):
    request = urllib.request.Request(url, headers={"User-Agent": USER_AGENT, "Accept": accept})
    with urllib.request.urlopen(request, timeout=40) as response:
        return response.read(16 * 1024 * 1024 + 1), {
            "source_url": url,
            "final_url": response.url,
            "status": response.status,
            "content_type": response.headers.get("Content-Type", ""),
            "user_agent": USER_AGENT,
            "accept": accept,
        }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    samples = []
    for kind in ("mod", "modpack"):
        query = urllib.parse.urlencode({
            "limit": 10, "index": "downloads", "facets": json.dumps([["project_type:" + kind]])
        })
        body, _ = get("https://api.modrinth.com/v2/search?" + query, "application/json")
        for hit in json.loads(body)["hits"]:
            if hit.get("icon_url"):
                samples.append({"provider": "Modrinth", "kind": kind, "id": hit["project_id"],
                                "name": hit["title"], "url": hit["icon_url"]})
    # Public CurseForge widget metadata, without API keys or account data.
    for project_id in (238222, 306612, 348521, 250398, 32274, 419699, 248787, 247560, 60089, 245755):
        try:
            body, _ = get("https://api.cfwidget.com/" + str(project_id), "application/json")
            project = json.loads(body)
            if project.get("thumbnail"):
                samples.append({"provider": "CurseForge", "kind": "mod", "id": str(project_id),
                                "name": project["title"], "url": project["thumbnail"]})
        except Exception as error:
            print("CurseForge metadata", project_id, str(error), flush=True)

    def download(sample):
        try:
            body, meta = get(sample["url"], "image/*")
            if len(body) > 16 * 1024 * 1024:
                raise ValueError("Image exceeds diagnostics size limit")
            name = sample["provider"] + "-" + sample["id"] + ".source"
            (args.output / name).write_bytes(body)
            return {**sample, **meta, "file": name, "bytes": len(body), "head32": body[:32].hex(),
                    "sha256": hashlib.sha256(body).hexdigest()}
        except Exception as error:
            return {**sample, "error": str(error)}

    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        results = list(pool.map(download, samples))
    (args.output / "samples.json").write_text(json.dumps(results, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(results, ensure_ascii=True, indent=2))


if __name__ == "__main__":
    main()
