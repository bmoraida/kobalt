import assert from 'node:assert/strict';
import { createHash } from 'node:crypto';
import { mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import test from 'node:test';
import { deflateRawSync } from 'node:zlib';
import { publish } from './reader-feed.mjs';

const url = 'https://example.invalid/kobalt/release.json';
const sha = bytes => createHash('sha256').update(bytes).digest('hex');

// Just enough of the ZIP format: local records, the central directory and its end.
function zip(files) {
    const locals = [], central = [];
    let offset = 0;
    for (const [name, text] of Object.entries(files)) {
        const data = deflateRawSync(Buffer.from(text));
        const local = Buffer.alloc(30);
        local.writeUInt32LE(0x04034b50, 0);
        local.writeUInt16LE(8, 8);
        local.writeUInt32LE(data.length, 18);
        local.writeUInt16LE(name.length, 26);
        const record = Buffer.alloc(46);
        record.writeUInt32LE(0x02014b50, 0);
        record.writeUInt16LE(8, 10);
        record.writeUInt32LE(data.length, 20);
        record.writeUInt16LE(name.length, 28);
        record.writeUInt32LE(offset, 42);
        locals.push(local, Buffer.from(name), data);
        central.push(record, Buffer.from(name));
        offset += 30 + name.length + data.length;
    }
    const end = Buffer.alloc(22);
    end.writeUInt32LE(0x06054b50, 0);
    end.writeUInt16LE(Object.keys(files).length, 10);
    end.writeUInt32LE(offset, 16);
    return Buffer.concat([...locals, ...central, end]);
}

function fixture(dir, version, buildNumber, { built = url, trial, ota = 'kindle-v1' } = {}) {
    const binary = Buffer.from(built + '\0', 'utf16le');
    const files = {
        'kobalt/assets/manifest.json': JSON.stringify({ version, buildNumber, readerOta: ota, readerTrial: trial }),
        'Kobalt-build.json': JSON.stringify({ executable_sha256: { 'kindle-armhf': sha(binary), 'kindle-softfp': sha(binary) } }),
        'kobalt/runtime/kindle-armhf/bin/kobalt': binary,
        'kobalt/runtime/kindle-softfp/bin/kobalt': binary
    };
    const path = join(dir, version + '-' + buildNumber + '.zip');
    writeFileSync(path, zip(files));
    return path;
}

test('reader feed keeps one increasing Kindle release per channel', t => {
    const scratch = resolve(process.env.KOBALT_TEST_TMP_ROOT || 'build');
    mkdirSync(scratch, { recursive: true });
    const dir = mkdtempSync(join(scratch, 'reader-feed-'));
    t.after(() => rmSync(dir, { recursive: true, force: true }));
    const out = join(dir, 'feed');
    const feed = () => JSON.parse(readFileSync(join(out, 'release.json')));
    const stable = fixture(dir, 'v1.0', 10);
    publish(url, stable, out);
    publish(url, fixture(dir, 'v1.1-beta.1', 11), out);
    assert.deepEqual(Object.keys(feed()).sort(), ['kindle', 'kindleBeta', 'packages']);
    const entry = feed().kindle;
    const bytes = readFileSync(stable);
    assert.deepEqual(entry, { file: 'kobalt-kindle-universal-' + sha(bytes) + '.zip', version: 'v1.0',
                              size: bytes.length, sha256: sha(bytes), ota: { format: 'kindle-v1', buildNumber: 10 } });
    assert.deepEqual(readFileSync(join(out, 'packages', entry.file)), bytes);
    assert.match(feed().kindleBeta.file, /^kobalt-kindle-universal-beta-[0-9a-f]{64}\.zip$/);
    assert.throws(() => publish(url, stable, out), /would ignore/);
    assert.throws(() => publish(url, fixture(dir, 'v1.2', 12, { trial: true }), out), /trial/);
    assert.throws(() => publish(url, fixture(dir, 'v1.2', 13, { ota: null }), out), /without/);
    assert.throws(() => publish(url, fixture(dir, 'v1.2', 14, { built: url + '.old' }), out), /not built with/);
    assert.throws(() => publish('http://example.invalid/release.json', stable, out), /HTTPS/);
    assert.equal(feed().kindle.version, 'v1.0');
});
