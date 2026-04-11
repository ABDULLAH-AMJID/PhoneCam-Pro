#!/usr/bin/env python3
"""
Create standard GitHub labels for PhoneCam Pro.
Run once after creating your repo:

  pip install PyGithub
  python .github/setup_labels.py YOUR_USERNAME PhoneCam-Pro YOUR_TOKEN
"""
import sys

def main():
    if len(sys.argv) < 4:
        print("Usage: python setup_labels.py <username> <repo> <token>")
        sys.exit(1)

    try:
        from github import Github
    except ImportError:
        print("pip install PyGithub")
        sys.exit(1)

    user, repo_name, token = sys.argv[1], sys.argv[2], sys.argv[3]
    g = Github(token)
    repo = g.get_user(user).get_repo(repo_name)

    labels = [
        ("bug",           "d73a4a", "Something is broken"),
        ("enhancement",   "4fffb0", "New feature or improvement"),
        ("documentation", "0075ca", "Docs only"),
        ("driver",        "e4e669", "C++ DirectShow driver related"),
        ("server",        "cfd3d7", "Python server related"),
        ("phone",         "bfd4f2", "Phone sender page related"),
        ("windows",       "0078D4", "Windows-specific"),
        ("macos",         "999999", "macOS-specific"),
        ("dependencies",  "0366d6", "Dependency update"),
        ("help wanted",   "008672", "Good for contributors"),
        ("good first issue", "7057ff", "Good for newcomers"),
        ("wontfix",       "ffffff", "Will not be addressed"),
        ("duplicate",     "cfd3d7", "Already reported"),
        ("question",      "d876e3", "Question or discussion"),
    ]

    existing = {l.name for l in repo.get_labels()}
    for name, color, desc in labels:
        if name not in existing:
            repo.create_label(name, color, desc)
            print(f"Created: {name}")
        else:
            print(f"Exists:  {name}")

    print("\nDone.")

if __name__ == "__main__":
    main()
