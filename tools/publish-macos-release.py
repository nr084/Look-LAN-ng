"""Publish a verified, locally Mac-built release using the authenticated GitHub CLI."""
import argparse
import hashlib
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPOSITORY = 'nr084/Look-LAN-ng'

def run(*args):
    result = subprocess.run([str(x) for x in args], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr or result.stdout)
    return result.stdout.strip()

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def release_by_tag(tag):
    # Draft tags may not exist as public Git refs yet. Resolve the authenticated
    # draft from the release listing, then use its stable numeric release ID.
    listing = json.loads(run('gh', 'api', f'repos/{REPOSITORY}/releases?per_page=100'))
    matches = [r for r in listing if r['tag_name'] == tag]
    if len(matches) != 1:
        raise SystemExit('Release tag is missing or ambiguous')
    return json.loads(run('gh', 'api', f'repos/{REPOSITORY}/releases/{matches[0]["id"]}'))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--version', required=True)
    parser.add_argument('--source-repo', type=Path, required=True)
    parser.add_argument('--notes', type=Path, required=True)
    parser.add_argument('--add-assets-to-published-release',action='store_true',help='Add the validated DMG to the Windows/Linux release without replacing other assets or notes')
    args = parser.parse_args()
    if sys.platform != 'darwin' or not re.fullmatch(r'\d+\.\d+\.\d+', args.version):
        raise SystemExit('Only stable macOS releases may be published here')
    proof = json.loads((ROOT / 'dist/macos-release-validation.json').read_text())
    if proof['version'] != args.version or proof['native_tests'] != 'passed' or proof['feature_complete'] is not True:
        raise SystemExit('Matching native validation is required')
    assets = [ROOT / 'dist' / name for name in proof['assets'] if name.endswith('.dmg')]
    if len(assets)!=1:
        raise SystemExit('Exactly one validated macOS DMG required; diagnostics ZIPs stay local')
    for file in assets:
        if not file.name.startswith('look@lan-ng-macos-') or digest(file) != proof['assets'][file.name]:
            raise SystemExit('Asset/proof mismatch')
    if run('git', '-C', args.source_repo, 'status', '--porcelain'):
        raise SystemExit('Commit reviewed release sources first')
    commit = run('git', '-C', args.source_repo, 'rev-parse', 'HEAD')
    remote = run('git', '-C', args.source_repo, 'remote', 'get-url', 'origin')
    if remote.rstrip('/').removesuffix('.git') != 'https://github.com/' + REPOSITORY:
        raise SystemExit('Unexpected source repository')
    tag = 'v' + args.version
    listing = json.loads(run('gh', 'api', f'repos/{REPOSITORY}/releases?per_page=100'))
    existing = next((r for r in listing if r['tag_name'] == tag), None)
    if existing and not existing['draft'] and not args.add_assets_to_published_release:
        raise SystemExit('Use explicit add-assets mode for a published Windows/Linux release')
    if args.add_assets_to_published_release:
        if not existing or existing['draft'] or existing['prerelease']:
            raise SystemExit('Add-assets mode requires the existing stable release')
        required={f'look@lan-ng-{arch}-{args.version}.zip' for arch in ['x86','x64','arm64','linux-x64']}
        if not required.issubset({a['name'] for a in existing['assets']}):
            raise SystemExit('Four published Windows/Linux ZIPs must be present')
    tag_before=run('gh','api',f'repos/{REPOSITORY}/git/ref/tags/{tag}','--jq','.object.sha') if args.add_assets_to_published_release else None
    preserved={a['name']:{k:a.get(k) for k in ['id','size','digest']} for a in existing['assets']} if existing else {}
    notes=args.notes.read_text()
    if existing and not existing['draft']:
        previous=existing.get('body') or ''
        # These sentences in the Windows/Linux v1.5.0 notes are superseded
        # by the validated Mac notes. Keep the platform results and hashes.
        previous=previous.replace(' DMG для macOS будет добавлен после нативной проверки.', '')
        previous=previous.replace(' A macOS DMG will be added after native validation.', '')
        block='<!-- macos-release -->\n'+notes+'\n<!-- /macos-release -->'
        notes=re.sub(r'<!-- macos-release -->.*?<!-- /macos-release -->',lambda _:block,previous,flags=re.S) if '<!-- macos-release -->' in previous else previous+'\n\n'+block
    if not existing:
        run('gh', 'release', 'create', tag, '--repo', REPOSITORY, '--target', commit,
            '--draft', '--title', 'Look@LAN-ng ' + args.version + ' — macOS', '--notes-file', args.notes)
    release = release_by_tag(tag)
    for file in assets:
        found = next((a for a in release['assets'] if a['name'] == file.name), None)
        if found:
            if found.get('digest') != 'sha256:' + digest(file) or found['size'] != file.stat().st_size:
                raise SystemExit('Existing draft asset differs')
        else:
            run('gh', 'release', 'upload', tag, file, '--repo', REPOSITORY)
    release = release_by_tag(tag)
    if {a['name'] for a in release['assets']} != set(preserved) | {f.name for f in assets}:
        raise SystemExit('Unexpected draft assets')
    for name,value in preserved.items():
        if {k:next(a for a in release['assets'] if a['name']==name).get(k) for k in ['id','size','digest']}!=value:
            raise SystemExit('Existing platform asset changed')
    for file in assets:
        found = next(a for a in release['assets'] if a['name'] == file.name)
        if found.get('digest') != 'sha256:' + digest(file) or found['size'] != file.stat().st_size:
            raise SystemExit('GitHub upload integrity mismatch')
    # Include the tag explicitly when finalizing a draft; preserve its identity.
    with tempfile.TemporaryDirectory(prefix='looklan-publish-') as temp:
        payload = Path(temp) / 'release.json'
        fields = {'body': notes}
        if not args.add_assets_to_published_release:
            fields.update(tag_name=tag, draft=False, prerelease=False, make_latest='true')
        payload.write_text(json.dumps(fields))
        run('gh', 'api', '--method', 'PATCH', f'repos/{REPOSITORY}/releases/{release["id"]}',
            '--input', payload)
    final = release_by_tag(tag)
    if final['draft'] or final['prerelease']:
        raise SystemExit('Release did not publish as stable')
    if tag_before and run('gh','api',f'repos/{REPOSITORY}/git/ref/tags/{tag}','--jq','.object.sha')!=tag_before:
        raise SystemExit('Published source tag changed')
    print(final['html_url'])

if __name__ == '__main__':
    main()
