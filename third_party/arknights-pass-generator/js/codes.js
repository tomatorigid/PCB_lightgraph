// ============================================================================
// HKR Studio (HIKARI STUDIO) - 纯前端零依赖真实条码与二维码编码引擎
// 1. encodeCode128B(text): ISO/IEC 15417 Code 128 Subset B 真实条形码（可编码编号/工号）
// 2. generateQRMatrix(text, preferredEc): ISO/IEC 18004 标准 QR Code（V1-V10，支持中文 UTF-8 与网址）
// ============================================================================

(function (root) {
  // --------------------------------------------------------------------------
  // 1. Code 128B 编码表 (0..106)
  // --------------------------------------------------------------------------
  const CODE128_PATTERNS = [
    "212222", "222122", "222221", "121223", "121322", "131222", "122213", "122312",
    "132212", "221213", "221312", "231212", "112232", "122132", "122231", "113222",
    "123122", "123221", "223211", "221132", "221231", "213212", "223112", "312131",
    "311222", "321122", "321221", "312212", "322112", "322211", "212123", "212321",
    "232121", "111323", "131123", "131321", "112313", "132113", "132311", "211313",
    "231113", "231311", "112133", "112331", "132131", "113123", "113321", "133121",
    "313121", "211331", "231131", "213113", "213311", "213131", "311123", "311321",
    "331121", "312113", "312311", "332111", "314111", "221411", "431111", "111224",
    "111422", "121124", "121421", "141122", "141221", "112214", "112412", "122114",
    "122411", "142112", "142211", "241211", "221114", "413111", "241112", "134111",
    "111242", "121142", "121241", "114212", "124112", "124211", "411212", "421112",
    "421211", "212141", "214121", "412121", "111143", "111341", "131141", "114113",
    "114311", "411113", "411311", "113141", "114131", "311141", "411131", "211412",
    "211214", "211232", "2331112"
  ];

  function encodeCode128B(rawText) {
    let clean = String(rawText || "").replace(/[^\x20-\x7E]/g, "");
    if (!clean) clean = "HKR-001";
    if (clean.length > 32) clean = clean.slice(0, 32);

    const symbols = [104]; // Start B
    let checksum = 104;
    for (let i = 0; i < clean.length; i++) {
      const code = clean.charCodeAt(i) - 32;
      symbols.push(code);
      checksum += code * (i + 1);
    }
    symbols.push(checksum % 103);
    symbols.push(106); // Stop

    const modules = [];
    for (let s = 0; s < symbols.length; s++) {
      const pattern = CODE128_PATTERNS[symbols[s]];
      for (let i = 0; i < pattern.length; i++) {
        const width = parseInt(pattern[i], 10);
        const isBar = i % 2 === 0 ? 1 : 0;
        for (let k = 0; k < width; k++) {
          modules.push(isBar);
        }
      }
    }
    return modules;
  }

  // --------------------------------------------------------------------------
  // 2. ISO/IEC 18004 QR Code 编码器 (Version 1..10, Byte Mode UTF-8, EC M/L)
  // --------------------------------------------------------------------------
  const GF_EXP = new Uint8Array(512);
  const GF_LOG = new Uint8Array(256);
  (function initGF() {
    let x = 1;
    for (let i = 0; i < 255; i++) {
      GF_EXP[i] = x;
      GF_LOG[x] = i;
      x <<= 1;
      if (x & 0x100) x ^= 0x11d;
    }
    for (let i = 255; i < 512; i++) {
      GF_EXP[i] = GF_EXP[i - 255];
    }
  })();

  function gfMul(a, b) {
    if (a === 0 || b === 0) return 0;
    return GF_EXP[GF_LOG[a] + GF_LOG[b]];
  }

  function polyMul(p, q) {
    const out = new Uint8Array(p.length + q.length - 1);
    for (let i = 0; i < p.length; i++) {
      for (let j = 0; j < q.length; j++) {
        out[i + j] ^= gfMul(p[i], q[j]);
      }
    }
    return out;
  }

  function getRsGenerator(ecCount) {
    let poly = new Uint8Array([1]);
    for (let i = 0; i < ecCount; i++) {
      poly = polyMul(poly, new Uint8Array([1, GF_EXP[i]]));
    }
    return poly;
  }

  function rsComputeEc(data, ecCount) {
    const gen = getRsGenerator(ecCount);
    const buf = new Uint8Array(data.length + ecCount);
    buf.set(data, 0);
    for (let i = 0; i < data.length; i++) {
      const coef = buf[i];
      if (coef !== 0) {
        for (let j = 1; j < gen.length; j++) {
          buf[i + j] ^= gfMul(gen[j], coef);
        }
      }
    }
    return buf.slice(data.length);
  }

  // [totalDataBytes, ecPerBlock, g1Count, g1Data, g2Count, g2Data]
  const QR_SPEC = {
    M: [
      null,
      [16, 10, 1, 16, 0, 0],
      [28, 16, 1, 28, 0, 0],
      [44, 26, 1, 44, 0, 0],
      [64, 18, 2, 32, 0, 0],
      [86, 24, 2, 43, 0, 0],
      [108, 16, 4, 27, 0, 0],
      [124, 18, 4, 31, 0, 0],
      [154, 22, 2, 38, 2, 39],
      [182, 22, 3, 36, 2, 37],
      [216, 26, 4, 43, 1, 44]
    ],
    L: [
      null,
      [19, 7, 1, 19, 0, 0],
      [34, 10, 1, 34, 0, 0],
      [55, 15, 1, 55, 0, 0],
      [80, 20, 1, 80, 0, 0],
      [108, 26, 1, 108, 0, 0],
      [136, 18, 2, 68, 0, 0],
      [156, 20, 2, 78, 0, 0],
      [194, 24, 2, 97, 0, 0],
      [232, 30, 2, 116, 0, 0],
      [274, 18, 2, 68, 2, 69]
    ]
  };

  const ALIGN_POS = [
    null,
    [],
    [6, 18],
    [6, 22],
    [6, 26],
    [6, 30],
    [6, 34],
    [6, 22, 38],
    [6, 24, 42],
    [6, 26, 46],
    [6, 28, 50]
  ];

  function toUtf8Bytes(str) {
    if (typeof TextEncoder !== "undefined") {
      return Array.from(new TextEncoder().encode(str));
    }
    const enc = unescape(encodeURIComponent(str));
    const arr = [];
    for (let i = 0; i < enc.length; i++) arr.push(enc.charCodeAt(i));
    return arr;
  }

  function maxByteCapacity(version, totalDataBytes) {
    const headerBits = version >= 10 ? 20 : 12;
    return Math.floor((totalDataBytes * 8 - headerBits) / 8);
  }

  function selectVersionAndEc(byteLen, preferredEc) {
    const firstLevel = preferredEc === "L" ? "L" : "M";
    const order = firstLevel === "M" ? ["M", "L"] : ["L"];
    for (const ec of order) {
      for (let v = 1; v <= 10; v++) {
        if (byteLen <= maxByteCapacity(v, QR_SPEC[ec][v][0])) {
          return { version: v, ecLevel: ec, truncatedLen: byteLen };
        }
      }
    }
    return { version: 10, ecLevel: "L", truncatedLen: maxByteCapacity(10, QR_SPEC.L[10][0]) };
  }

  function buildCodewords(bytes, version, spec) {
    const [totalData, ecPerBlock, g1Count, g1Data, g2Count, g2Data] = spec;
    const bits = [];
    const pushBits = (val, count) => {
      for (let i = count - 1; i >= 0; i--) bits.push((val >> i) & 1);
    };

    pushBits(0b0100, 4); // Byte mode
    pushBits(bytes.length, version >= 10 ? 16 : 8);
    for (let i = 0; i < bytes.length; i++) pushBits(bytes[i], 8);

    const maxBits = totalData * 8;
    const term = Math.min(4, maxBits - bits.length);
    for (let i = 0; i < term; i++) bits.push(0);
    while (bits.length % 8 !== 0) bits.push(0);

    const padBytes = [0xec, 0x11];
    let pIdx = 0;
    while (bits.length < maxBits) {
      pushBits(padBytes[pIdx & 1], 8);
      pIdx++;
    }

    const dataBytes = new Uint8Array(totalData);
    for (let i = 0; i < totalData; i++) {
      let b = 0;
      for (let k = 0; k < 8; k++) b = (b << 1) | bits[i * 8 + k];
      dataBytes[i] = b;
    }

    const dataBlocks = [];
    const ecBlocks = [];
    let offset = 0;
    for (let i = 0; i < g1Count; i++) {
      const blk = dataBytes.slice(offset, offset + g1Data);
      offset += g1Data;
      dataBlocks.push(blk);
      ecBlocks.push(rsComputeEc(blk, ecPerBlock));
    }
    for (let i = 0; i < g2Count; i++) {
      const blk = dataBytes.slice(offset, offset + g2Data);
      offset += g2Data;
      dataBlocks.push(blk);
      ecBlocks.push(rsComputeEc(blk, ecPerBlock));
    }

    const interleaved = [];
    const maxDataLen = Math.max(g1Data, g2Data);
    for (let i = 0; i < maxDataLen; i++) {
      for (let b = 0; b < dataBlocks.length; b++) {
        if (i < dataBlocks[b].length) interleaved.push(dataBlocks[b][i]);
      }
    }
    for (let i = 0; i < ecPerBlock; i++) {
      for (let b = 0; b < ecBlocks.length; b++) {
        interleaved.push(ecBlocks[b][i]);
      }
    }
    return interleaved;
  }

  function createEmptyGrid(size) {
    const grid = new Array(size);
    const isFunc = new Array(size);
    for (let r = 0; r < size; r++) {
      grid[r] = new Uint8Array(size);
      isFunc[r] = new Uint8Array(size);
    }
    return { grid, isFunc };
  }

  function setModule(grid, isFunc, r, c, val, func) {
    const size = grid.length;
    if (r < 0 || r >= size || c < 0 || c >= size) return;
    grid[r][c] = val ? 1 : 0;
    if (func) isFunc[r][c] = 1;
  }

  function placeFinderAndSeparator(grid, isFunc, topR, leftC) {
    for (let dr = -1; dr <= 7; dr++) {
      for (let dc = -1; dc <= 7; dc++) {
        const r = topR + dr;
        const c = leftC + dc;
        if (r < 0 || r >= grid.length || c < 0 || c >= grid.length) continue;
        const inOuter = dr >= 0 && dr <= 6 && dc >= 0 && dc <= 6;
        const dark = inOuter && (
          dr === 0 || dr === 6 || dc === 0 || dc === 6 ||
          (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4)
        );
        setModule(grid, isFunc, r, c, dark ? 1 : 0, true);
      }
    }
  }

  function placeAlignment(grid, isFunc, centerR, centerC) {
    for (let dr = -2; dr <= 2; dr++) {
      for (let dc = -2; dc <= 2; dc++) {
        const dark = Math.max(Math.abs(dr), Math.abs(dc)) !== 1;
        setModule(grid, isFunc, centerR + dr, centerC + dc, dark ? 1 : 0, true);
      }
    }
  }

  function bchFormat(ecLevel, maskId) {
    const ecCode = ecLevel === "L" ? 1 : 0; // M=00, L=01
    const data = (ecCode << 3) | maskId;
    let rem = data << 10;
    for (let i = 14; i >= 10; i--) {
      if ((rem >> i) & 1) rem ^= 0x537 << (i - 10);
    }
    return ((data << 10) | rem) ^ 0x5412;
  }

  function bchVersion(version) {
    let rem = version << 12;
    for (let i = 17; i >= 12; i--) {
      if ((rem >> i) & 1) rem ^= 0x1f25 << (i - 12);
    }
    return (version << 12) | rem;
  }

  function writeFormatAndVersion(grid, isFunc, version, ecLevel, maskId) {
    const size = grid.length;
    const fmt = bchFormat(ecLevel, maskId);

    for (let i = 0; i <= 5; i++) setModule(grid, isFunc, 8, i, (fmt >> (14 - i)) & 1, true);
    setModule(grid, isFunc, 8, 7, (fmt >> 8) & 1, true);
    setModule(grid, isFunc, 8, 8, (fmt >> 7) & 1, true);
    setModule(grid, isFunc, 7, 8, (fmt >> 6) & 1, true);
    for (let i = 0; i <= 5; i++) setModule(grid, isFunc, 5 - i, 8, (fmt >> (5 - i)) & 1, true);

    for (let i = 0; i < 7; i++) setModule(grid, isFunc, size - 1 - i, 8, (fmt >> (14 - i)) & 1, true);
    for (let i = 0; i < 8; i++) setModule(grid, isFunc, 8, size - 8 + i, (fmt >> (7 - i)) & 1, true);

    setModule(grid, isFunc, size - 8, 8, 1, true); // Dark module

    if (version >= 7) {
      const verBits = bchVersion(version);
      for (let i = 0; i < 18; i++) {
        const bit = (verBits >> i) & 1;
        const a = Math.floor(i / 3);
        const b = size - 11 + (i % 3);
        setModule(grid, isFunc, b, a, bit, true);
        setModule(grid, isFunc, a, b, bit, true);
      }
    }
  }

  function placeDataBits(grid, isFunc, codewords) {
    const size = grid.length;
    let bitIdx = 0;
    const totalBits = codewords.length * 8;
    let upward = true;

    for (let rightCol = size - 1; rightCol >= 1; rightCol -= 2) {
      if (rightCol === 6) rightCol = 5;
      for (let step = 0; step < size; step++) {
        const r = upward ? size - 1 - step : step;
        for (let dx = 0; dx < 2; dx++) {
          const c = rightCol - dx;
          if (isFunc[r][c]) continue;
          let bit = 0;
          if (bitIdx < totalBits) {
            bit = (codewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1;
            bitIdx++;
          }
          grid[r][c] = bit;
        }
      }
      upward = !upward;
    }
  }

  function maskCondition(maskId, r, c) {
    switch (maskId) {
      case 0: return (r + c) % 2 === 0;
      case 1: return r % 2 === 0;
      case 2: return c % 3 === 0;
      case 3: return (r + c) % 3 === 0;
      case 4: return (Math.floor(r / 2) + Math.floor(c / 3)) % 2 === 0;
      case 5: return ((r * c) % 2) + ((r * c) % 3) === 0;
      case 6: return (((r * c) % 2) + ((r * c) % 3)) % 2 === 0;
      case 7: return (((r + c) % 2) + ((r * c) % 3)) % 2 === 0;
      default: return false;
    }
  }

  function applyMask(grid, isFunc, maskId) {
    const size = grid.length;
    for (let r = 0; r < size; r++) {
      for (let c = 0; c < size; c++) {
        if (!isFunc[r][c] && maskCondition(maskId, r, c)) {
          grid[r][c] ^= 1;
        }
      }
    }
  }

  function scorePenalty(grid) {
    const size = grid.length;
    let penalty = 0;

    // Rule 1: 5+ adjacent same-color in row / col
    for (let r = 0; r < size; r++) {
      let runColor = grid[r][0];
      let runLen = 1;
      for (let c = 1; c < size; c++) {
        if (grid[r][c] === runColor) {
          runLen++;
        } else {
          if (runLen >= 5) penalty += 3 + (runLen - 5);
          runColor = grid[r][c];
          runLen = 1;
        }
      }
      if (runLen >= 5) penalty += 3 + (runLen - 5);
    }
    for (let c = 0; c < size; c++) {
      let runColor = grid[0][c];
      let runLen = 1;
      for (let r = 1; r < size; r++) {
        if (grid[r][c] === runColor) {
          runLen++;
        } else {
          if (runLen >= 5) penalty += 3 + (runLen - 5);
          runColor = grid[r][c];
          runLen = 1;
        }
      }
      if (runLen >= 5) penalty += 3 + (runLen - 5);
    }

    // Rule 2: 2x2 same-color blocks
    for (let r = 0; r < size - 1; r++) {
      for (let c = 0; c < size - 1; c++) {
        const v = grid[r][c];
        if (v === grid[r][c + 1] && v === grid[r + 1][c] && v === grid[r + 1][c + 1]) {
          penalty += 3;
        }
      }
    }

    // Rule 3: 1:1:3:1:1 finder-like patterns
    const matchPattern = (arr, start, dir) => {
      const patA = [1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0];
      const patB = [0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1];
      let okA = true;
      let okB = true;
      for (let k = 0; k < 11; k++) {
        const v = dir === 0 ? arr[start + k] : arr[start + k][dir - 1];
        if (v !== patA[k]) okA = false;
        if (v !== patB[k]) okB = false;
        if (!okA && !okB) return false;
      }
      return true;
    };
    for (let r = 0; r < size; r++) {
      for (let c = 0; c <= size - 11; c++) {
        if (matchPattern(grid[r], c, 0)) penalty += 40;
      }
    }
    for (let c = 0; c < size; c++) {
      for (let r = 0; r <= size - 11; r++) {
        if (matchPattern(grid, r, c + 1)) penalty += 40;
      }
    }

    // Rule 4: dark ratio deviation from 50%
    let darkCount = 0;
    for (let r = 0; r < size; r++) {
      for (let c = 0; c < size; c++) darkCount += grid[r][c];
    }
    const pct = (darkCount * 100) / (size * size);
    const kPrev = Math.floor(Math.abs(pct - 50) / 5);
    penalty += kPrev * 10;

    return penalty;
  }

  function generateQRMatrix(rawText, preferredEc) {
    const text = (rawText && String(rawText).trim()) ? String(rawText).trim() : "https://c1ement314.github.io/arknights-pass-generator/";
    const allBytes = toUtf8Bytes(text);
    const sel = selectVersionAndEc(allBytes.length, preferredEc || "M");
    const payloadBytes = allBytes.slice(0, sel.truncatedLen);
    const spec = QR_SPEC[sel.ecLevel][sel.version];
    const codewords = buildCodewords(payloadBytes, sel.version, spec);

    const size = sel.version * 4 + 17;
    const { grid, isFunc } = createEmptyGrid(size);

    placeFinderAndSeparator(grid, isFunc, 0, 0);
    placeFinderAndSeparator(grid, isFunc, 0, size - 7);
    placeFinderAndSeparator(grid, isFunc, size - 7, 0);

    // Timing patterns
    for (let i = 8; i < size - 8; i++) {
      const bit = i % 2 === 0 ? 1 : 0;
      setModule(grid, isFunc, 6, i, bit, true);
      setModule(grid, isFunc, i, 6, bit, true);
    }

    // Alignment patterns (only skip the 3 finder corners, never skip timing-line overlaps on V7+)
    const pos = ALIGN_POS[sel.version];
    for (let i = 0; i < pos.length; i++) {
      for (let j = 0; j < pos.length; j++) {
        if ((i === 0 && j === 0) || (i === 0 && j === pos.length - 1) || (i === pos.length - 1 && j === 0)) {
          continue;
        }
        placeAlignment(grid, isFunc, pos[i], pos[j]);
      }
    }

    // Reserve format + version slots before placing data bits
    writeFormatAndVersion(grid, isFunc, sel.version, sel.ecLevel, 0);
    placeDataBits(grid, isFunc, codewords);

    let bestMask = 0;
    let bestScore = Infinity;
    for (let m = 0; m < 8; m++) {
      applyMask(grid, isFunc, m);
      writeFormatAndVersion(grid, isFunc, sel.version, sel.ecLevel, m);
      const score = scorePenalty(grid);
      if (score < bestScore) {
        bestScore = score;
        bestMask = m;
      }
      applyMask(grid, isFunc, m); // revert
    }

    applyMask(grid, isFunc, bestMask);
    writeFormatAndVersion(grid, isFunc, sel.version, sel.ecLevel, bestMask);

    return {
      version: sel.version,
      size,
      ecLevel: sel.ecLevel,
      modules: grid
    };
  }

  const api = { encodeCode128B, generateQRMatrix };
  root.HKR_CODES = api;
  if (typeof module !== "undefined" && module.exports) {
    module.exports = api;
  }
})(typeof window !== "undefined" ? window : globalThis);
