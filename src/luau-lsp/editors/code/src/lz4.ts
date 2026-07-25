/**
 * Minimal LZ4 block decompressor.
 * Handles raw LZ4 block format as produced by Roblox's lz4compress().
 */
export function decompressLz4Block(input: Buffer, uncompressedSize: number): Buffer {
  const output = Buffer.alloc(uncompressedSize);
  let srcIdx = 0;
  let dstIdx = 0;

  while (srcIdx < input.length && dstIdx < uncompressedSize) {
    const token = input[srcIdx++];
    
    // Literal length
    let literalLen = (token >> 4) & 0x0f;
    if (literalLen === 15) {
      let extra: number;
      do {
        extra = input[srcIdx++];
        literalLen += extra;
      } while (extra === 255);
    }
    
    // Copy literals
    input.copy(output, dstIdx, srcIdx, srcIdx + literalLen);
    srcIdx += literalLen;
    dstIdx += literalLen;
    
    if (dstIdx >= uncompressedSize) break;
    
    // Match offset (2 bytes LE)
    const offset = input[srcIdx] | (input[srcIdx + 1] << 8);
    srcIdx += 2;
    
    // Match length
    let matchLen = (token & 0x0f) + 4;
    if ((token & 0x0f) === 15) {
      let extra: number;
      do {
        extra = input[srcIdx++];
        matchLen += extra;
      } while (extra === 255);
    }
    
    // Copy match (byte-by-byte for overlapping copies)
    let matchPos = dstIdx - offset;
    for (let i = 0; i < matchLen; i++) {
      output[dstIdx++] = output[matchPos++];
    }
  }
  
  return output.subarray(0, dstIdx);
}
