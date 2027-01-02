// Turn a release Kindle ZIP into a static update feed: release.json and packages/.
import { createHash } from 'node:crypto';
import { copyFileSync, existsSync, mkdirSync, readFileSync, renameSync, statSync, writeFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import { inflateRawSync } from 'node:zlib';

const usage = 'Usage: node tools/ota/reader-feed.mjs FEED_URL KINDLE_ZIP [OUTPUT_FOLDER]';
const digest = data => createHash('sha256').update(data).digest('hex');

// Read with Node alone: the computer that uploads a build need not have CMake.
function zipEntries(zip) {
    const end = zip.lastIndexOf(Buffer.from([0x50, 0x4b, 5, 6]));
    if (end < 0 || end + 22 > zip.length) throw new Error('Not a ZIP file');
    const entries = new Map();
    let offset = zip.readUInt32LE(end + 16);
    for (let i = zip.readUInt16LE(end + 10); i > 0; --i) {
        if (zip.readUInt32LE(offset) !== 0x02014b50) throw new Error('Damaged ZIP directory');
        const method = zip.readUInt16LE(offset + 10);
        const size = zip.readUInt32LE(offset + 20);
        const length = zip.readUInt16LE(offset + 28);
        const local = zip.readUInt32LE(offset + 42);
        entries.set(zip.toString('utf8', offset + 46, offset + 46 + length), () => {
            const start = local + 30 + zip.readUInt16LE(local + 26) + zip.readUInt16LE(local + 28);
            const data = zip.subarray(start, start + size);
            if (method === 0) return data;
            if (method === 8) return inflateRawSync(data);
            throw new Error('Unsupported ZIP compression');
        });
        offset += 46 + length + zip.readUInt16LE(offset + 30) + zip.readUInt16LE(offset + 32);
    }
    return entries;
}

// Refuse a package that the Kindle would reject, or that would never ask this feed again.
function inspect(zip, url) {
    const entries = zipEntries(zip);
    const read = name => {
        if (!entries.has(name)) throw new Error('Missing ' + name + '. Expected the universal Kindle ZIP.');
        return entries.get(name)();
    };
    const { version, buildNumber, readerOta, readerTrial } = JSON.parse(read('kobalt/assets/manifest.json'));
    if (readerTrial === true) throw new Error('This is a local trial package. Never publish it.');
    if (readerOta !== 'kindle-v1')
        throw new Error('This package was built without KOBALT_READER_UPDATE_URL');
    if (!Number.isInteger(buildNumber) || buildNumber < 1 || buildNumber > 2100000000
        || !/^v\d+\.\d+(?:\.\d+)?(?:-(?:alpha|beta|RC|nightly)\.\d+)?$/.test(version))
        throw new Error('Unsupported version or build number: ' + version + ', ' + buildNumber);
    const hashes = JSON.parse(read('Kobalt-build.json')).executable_sha256;
    for (const abi of ['kindle-armhf', 'kindle-softfp']) {
        const binary = read('kobalt/runtime/' + abi + '/bin/kobalt');
        if (digest(binary) !== hashes?.[abi]) throw new Error(abi + ' executable checksum mismatch');
        if (!['utf8', 'utf16le'].some(encoding => binary.includes(Buffer.from(url + '\0', encoding))))
            throw new Error(abi + ' was not built with ' + url);
    }
    return { version, buildNumber };
}

export function publish(url, file, folder) {
    if (!/^https:\/\/[A-Za-z0-9.-]+(:\d+)?(\/[A-Za-z0-9._~-]+)*\/release\.json$/.test(url))
        throw new Error('The feed URL must be HTTPS and end in /release.json');
    if (statSync(file).size > 256 * 1024 * 1024) throw new Error('The reader accepts ZIPs up to 256 MiB');
    const zip = readFileSync(file);
    const { version, buildNumber } = inspect(zip, url);
    // Stable readers ignore suffixed versions, so those go to Beta or Nightly.
    const suffix = version.includes('-nightly.') ? 'Nightly' : version.includes('-') ? 'Beta' : '';
    const key = 'kindle' + suffix;
    const manifest = join(folder, 'release.json');
    const feed = existsSync(manifest) ? JSON.parse(readFileSync(manifest)) : { packages: {} };
    if (feed[key] && buildNumber <= feed[key].ota.buildNumber)
        throw new Error('Kindles would ignore build ' + buildNumber + '. The feed already offers build '
                        + feed[key].ota.buildNumber + '.');
    const sha256 = digest(zip);
    const name = 'kobalt-kindle-universal' + (suffix && '-' + suffix.toLowerCase()) + '-' + sha256 + '.zip';
    feed[key] = { file: name, version, size: zip.length, sha256, ota: { format: 'kindle-v1', buildNumber } };
    mkdirSync(join(folder, 'packages'), { recursive: true });
    copyFileSync(file, join(folder, 'packages', name));
    // Publish last, so the feed never names a package that is not there yet.
    writeFileSync(manifest + '.tmp', JSON.stringify(feed, null, 2) + '\n');
    renameSync(manifest + '.tmp', manifest);
    return { key, version, buildNumber, name, channel: suffix || 'Stable' };
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
    try {
        const [url, file, output = 'build/ota-feed', ...rest] = process.argv.slice(2);
        if (!url || !file || rest.length) throw new Error(usage);
        const folder = resolve(output);
        const { version, buildNumber, name, channel } = publish(url, file, folder);
        console.log(`Added ${version} (build ${buildNumber}) to the ${channel} channel in ${folder}`);
        console.log(`Upload packages/${name} first, then release.json.`);
    } catch (error) {
        console.error(error.message);
        process.exitCode = 1;
    }
}
