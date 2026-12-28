// ============================================================================
// HKR Studio (HIKARI STUDIO) - 高清 Canvas 2D 工业科幻渲染引擎
// 1. 干员通行证：1:1 复刻朝陇山明日方舟通行认证结构（590x1180），强化三段斜向渐变+光泽
// 2. 人员工牌（竖版 / 横版）：终末地工业 HUD 视觉语言 + CR80 实体工牌双版式 + 全色区定制
// ============================================================================

window.HKR_RENDERER = (function () {
  const FONT_SANS = '"Microsoft YaHei", "PingFang SC", "Hiragino Sans GB", "Segoe UI", sans-serif';
  const FONT_MONO = '"Consolas", "JetBrains Mono", "Courier New", monospace';
  const FONT_COND = '"Arial Narrow", "Impact", "Bahnschrift", "Microsoft YaHei", sans-serif';

  function parseHex(hex) {
    const clean = (hex || "#000000").replace("#", "").trim();
    const full = clean.length === 3
      ? clean.split("").map((c) => c + c).join("")
      : clean.padEnd(6, "0").slice(0, 6);
    const num = parseInt(full, 16);
    if (Number.isNaN(num)) return { r: 18, g: 19, b: 22 };
    return {
      r: (num >> 16) & 255,
      g: (num >> 8) & 255,
      b: num & 255
    };
  }

  function hexToRgba(hex, alpha) {
    const { r, g, b } = parseHex(hex);
    return `rgba(${r}, ${g}, ${b}, ${alpha})`;
  }

  function isLightColor(hex) {
    const { r, g, b } = parseHex(hex);
    const lum = (0.299 * r + 0.587 * g + 0.114 * b) / 255;
    return lum > 0.62;
  }

  function mixHex(hexA, hexB, ratio) {
    const a = parseHex(hexA);
    const b = parseHex(hexB);
    const t = Math.max(0, Math.min(1, ratio));
    const ch = (x, y) => Math.round(x + (y - x) * t).toString(16).padStart(2, "0");
    return `#${ch(a.r, b.r)}${ch(a.g, b.g)}${ch(a.b, b.b)}`;
  }

  function resolveBadgePalette(theme, custom) {
    const c = custom || {};
    const accent = c.accent || theme.accent || "#FFE600";
    const dark = c.dark || theme.dark || "#121316";
    const bg = c.bg || theme.bg || "#ECEEEF";
    const isDarkSurface = !isLightColor(bg);
    const accentInk = isLightColor(accent) ? "#121316" : "#FFFFFF";
    const darkInk = isLightColor(dark) ? "#121316" : "#FFFFFF";
    const panel = isDarkSurface ? mixHex(bg, "#FFFFFF", 0.08) : "#FFFFFF";
    const ink = isDarkSurface ? "#F8FAFC" : "#121316";
    const muted = isDarkSurface ? "#94A3B8" : "#64748B";
    const border = isDarkSurface ? "rgba(255, 255, 255, 0.14)" : "rgba(15, 23, 42, 0.12)";
    const dot = isDarkSurface ? "rgba(255, 255, 255, 0.06)" : "rgba(15, 23, 42, 0.08)";
    const barcode = isDarkSurface ? "#E2E8F0" : "#121316";
    return {
      accent,
      accentInk,
      dark,
      darkInk,
      bg,
      isDarkSurface,
      panel,
      ink,
      muted,
      border,
      dot,
      barcode
    };
  }

  function roundRectPath(ctx, x, y, w, h, r) {
    const radius = Math.min(r, w / 2, h / 2);
    ctx.beginPath();
    ctx.moveTo(x + radius, y);
    ctx.lineTo(x + w - radius, y);
    ctx.quadraticCurveTo(x + w, y, x + w, y + radius);
    ctx.lineTo(x + w, y + h - radius);
    ctx.quadraticCurveTo(x + w, y + h, x + w - radius, y + h);
    ctx.lineTo(x + radius, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - radius);
    ctx.lineTo(x, y + radius);
    ctx.quadraticCurveTo(x, y, x + radius, y);
    ctx.closePath();
  }

  // 45度切角矩形（终末地/方舟工业核心几何）
  function chamferRectPath(ctx, x, y, w, h, cutTL, cutTR, cutBR, cutBL) {
    const tl = cutTL || 0;
    const tr = cutTR !== undefined ? cutTR : tl;
    const br = cutBR !== undefined ? cutBR : tl;
    const bl = cutBL !== undefined ? cutBL : tl;
    ctx.beginPath();
    ctx.moveTo(x + tl, y);
    ctx.lineTo(x + w - tr, y);
    if (tr > 0) ctx.lineTo(x + w, y + tr);
    ctx.lineTo(x + w, y + h - br);
    if (br > 0) ctx.lineTo(x + w - br, y + h);
    ctx.lineTo(x + bl, y + h);
    if (bl > 0) ctx.lineTo(x, y + h - bl);
    ctx.lineTo(x, y + tl);
    ctx.closePath();
  }

  // 官方通行认证标准刀版外轮廓 (590 x 1180 坐标系)
  function tracePassOuterPath(ctx) {
    ctx.beginPath();
    ctx.moveTo(0, 0);
    ctx.lineTo(590, 0);
    ctx.lineTo(590, 96);
    ctx.lineTo(574, 112);
    ctx.lineTo(574, 691);
    ctx.lineTo(590, 707);
    ctx.lineTo(590, 1165);
    ctx.lineTo(575, 1180);
    ctx.lineTo(0, 1180);
    ctx.closePath();
  }

  // 官方三孔挂槽路径 (左圆 + 中胶囊 + 右圆)
  function tracePassHoles(ctx) {
    ctx.beginPath();
    ctx.moveTo(42 + 18, 42);
    ctx.arc(42, 42, 18, 0, Math.PI * 2);
    ctx.closePath();

    ctx.moveTo(178, 24);
    ctx.lineTo(414, 24);
    ctx.arc(414, 42, 18, -Math.PI / 2, Math.PI / 2);
    ctx.lineTo(178, 60);
    ctx.arc(178, 42, 18, Math.PI / 2, (Math.PI * 3) / 2);
    ctx.closePath();

    ctx.moveTo(550 + 18, 42);
    ctx.arc(550, 42, 18, 0, Math.PI * 2);
    ctx.closePath();
  }

  function drawHazardStripes(ctx, x, y, w, h, stripeW, colorA, colorB) {
    ctx.save();
    ctx.beginPath();
    ctx.rect(x, y, w, h);
    ctx.clip();
    ctx.fillStyle = colorB;
    ctx.fillRect(x, y, w, h);
    ctx.fillStyle = colorA;
    const step = stripeW * 2;
    for (let sx = x - h; sx < x + w + h; sx += step) {
      ctx.beginPath();
      ctx.moveTo(sx, y + h);
      ctx.lineTo(sx + stripeW, y + h);
      ctx.lineTo(sx + stripeW + h, y);
      ctx.lineTo(sx + h, y);
      ctx.closePath();
      ctx.fill();
    }
    ctx.restore();
  }

  function drawDotGrid(ctx, x, y, w, h, step, color) {
    ctx.save();
    ctx.fillStyle = color;
    for (let gx = x; gx <= x + w; gx += step) {
      for (let gy = y; gy <= y + h; gy += step) {
        ctx.fillRect(gx, gy, 2, 2);
      }
    }
    ctx.restore();
  }

  // 程序化终末地矢量地形等高线（基于工号/编号确定性生成，支持任意 DPI 无锯齿输出）
  function drawContourOverlay(ctx, x, y, w, h, seedText, strokeColor, lineW) {
    let seed = 2166136261;
    const str = String(seedText || "HKR-001");
    for (let i = 0; i < str.length; i++) {
      seed ^= str.charCodeAt(i);
      seed = Math.imul(seed, 16777619);
    }
    const rand = () => {
      seed = (Math.imul(seed, 1664525) + 1013904223) >>> 0;
      return seed / 4294967296;
    };

    ctx.save();
    ctx.beginPath();
    ctx.rect(x, y, w, h);
    ctx.clip();
    ctx.strokeStyle = strokeColor;
    ctx.lineWidth = lineW || 1.2;

    const peaks = 2 + (Math.floor(rand() * 2) % 2);
    const baseSpan = Math.max(Math.min(w, h) * 0.72, Math.max(w, h) * 0.24);
    for (let p = 0; p < peaks; p++) {
      const cx = x + w * (0.14 + (p + rand() * 0.65) / peaks);
      const cy = y + h * (0.18 + rand() * 0.64);
      const p1 = rand() * Math.PI * 2;
      const p2 = rand() * Math.PI * 2;
      const p3 = rand() * Math.PI * 2;
      const a1 = 0.14 + rand() * 0.10;
      const a2 = 0.08 + rand() * 0.08;
      const a3 = 0.03 + rand() * 0.04;
      const stretchX = 1.15 + rand() * 0.65;
      const rings = 5;

      for (let ring = 1; ring <= rings; ring++) {
        const baseR = baseSpan * (0.18 + ring * 0.23);
        const steps = 60;
        ctx.beginPath();
        for (let i = 0; i <= steps; i++) {
          const theta = (i / steps) * Math.PI * 2;
          const mod = 1 + a1 * Math.sin(2 * theta + p1) + a2 * Math.cos(3 * theta + p2) + a3 * Math.sin(5 * theta + p3);
          const rr = baseR * mod;
          const px = cx + Math.cos(theta) * rr * stretchX;
          const py = cy + Math.sin(theta) * rr;
          if (i === 0) ctx.moveTo(px, py);
          else ctx.lineTo(px, py);
        }
        ctx.closePath();
        ctx.stroke();
      }
    }
    ctx.restore();
  }

  // 5种原创矢量职业/阵营徽章
  function drawEmblem(ctx, type, cx, cy, r, color) {
    ctx.save();
    ctx.fillStyle = color;
    ctx.strokeStyle = color;
    ctx.lineWidth = Math.max(2, r * 0.14);

    if (type === "diamond") {
      ctx.beginPath();
      ctx.moveTo(cx, cy - r);
      ctx.lineTo(cx + r * 0.72, cy);
      ctx.lineTo(cx, cy + r);
      ctx.lineTo(cx - r * 0.72, cy);
      ctx.closePath();
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(cx, cy - r * 0.48);
      ctx.lineTo(cx + r * 0.34, cy);
      ctx.lineTo(cx, cy + r * 0.48);
      ctx.lineTo(cx - r * 0.34, cy);
      ctx.closePath();
      ctx.fill();
    } else if (type === "crosshair") {
      ctx.beginPath();
      ctx.arc(cx, cy, r * 0.68, 0, Math.PI * 2);
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(cx - r, cy); ctx.lineTo(cx - r * 0.35, cy);
      ctx.moveTo(cx + r * 0.35, cy); ctx.lineTo(cx + r, cy);
      ctx.moveTo(cx, cy - r); ctx.lineTo(cx, cy - r * 0.35);
      ctx.moveTo(cx, cy + r * 0.35); ctx.lineTo(cx, cy + r);
      ctx.stroke();
      ctx.beginPath();
      ctx.arc(cx, cy, r * 0.18, 0, Math.PI * 2);
      ctx.fill();
    } else if (type === "shield") {
      ctx.beginPath();
      ctx.moveTo(cx, cy - r * 0.92);
      ctx.lineTo(cx + r * 0.78, cy - r * 0.52);
      ctx.lineTo(cx + r * 0.65, cy + r * 0.35);
      ctx.lineTo(cx, cy + r * 0.95);
      ctx.lineTo(cx - r * 0.65, cy + r * 0.35);
      ctx.lineTo(cx - r * 0.78, cy - r * 0.52);
      ctx.closePath();
      ctx.stroke();
      ctx.beginPath();
      ctx.moveTo(cx, cy - r * 0.45);
      ctx.lineTo(cx + r * 0.38, cy);
      ctx.lineTo(cx, cy + r * 0.45);
      ctx.lineTo(cx - r * 0.38, cy);
      ctx.closePath();
      ctx.fill();
    } else if (type === "chevron") {
      const w = r * 0.72;
      const t = r * 0.28;
      for (const dy of [-r * 0.34, r * 0.22]) {
        ctx.beginPath();
        ctx.moveTo(cx - w, cy + dy + r * 0.22);
        ctx.lineTo(cx, cy + dy - r * 0.35);
        ctx.lineTo(cx + w, cy + dy + r * 0.22);
        ctx.lineTo(cx + w, cy + dy + r * 0.22 + t);
        ctx.lineTo(cx, cy + dy - r * 0.35 + t);
        ctx.lineTo(cx - w, cy + dy + r * 0.22 + t);
        ctx.closePath();
        ctx.fill();
      }
    } else {
      ctx.beginPath();
      for (let i = 0; i < 8; i++) {
        const angle = (i * Math.PI) / 4 - Math.PI / 2;
        const rad = i % 2 === 0 ? r : r * 0.32;
        const px = cx + Math.cos(angle) * rad;
        const py = cy + Math.sin(angle) * rad;
        if (i === 0) ctx.moveTo(px, py);
        else ctx.lineTo(px, py);
      }
      ctx.closePath();
      ctx.fill();
    }
    ctx.restore();
  }

  // 复用离屏画布对透明职业/自定义徽标进行高保真单色着色
  let tintCanvas = null;
  function drawEmblemImage(ctx, img, cx, cy, boxSize, color, keepOriginal, alpha) {
    const a = alpha !== undefined ? alpha : 1;
    if (!img || !img.naturalWidth || !img.naturalHeight) {
      ctx.save();
      ctx.globalAlpha = a;
      drawEmblem(ctx, "star", cx, cy, boxSize * 0.42, color);
      ctx.restore();
      return;
    }

    const scale = Math.min(boxSize / img.naturalWidth, boxSize / img.naturalHeight);
    const dw = img.naturalWidth * scale;
    const dh = img.naturalHeight * scale;
    const dx = cx - dw / 2;
    const dy = cy - dh / 2;

    if (keepOriginal) {
      ctx.save();
      ctx.globalAlpha = a;
      ctx.drawImage(img, dx, dy, dw, dh);
      ctx.restore();
      return;
    }

    if (!tintCanvas) tintCanvas = document.createElement("canvas");
    const tw = Math.max(1, Math.round(dw * 3));
    const th = Math.max(1, Math.round(dh * 3));
    if (tintCanvas.width !== tw || tintCanvas.height !== th) {
      tintCanvas.width = tw;
      tintCanvas.height = th;
    }
    const tctx = tintCanvas.getContext("2d");
    tctx.clearRect(0, 0, tw, th);
    tctx.globalCompositeOperation = "source-over";
    tctx.drawImage(img, 0, 0, tw, th);
    tctx.globalCompositeOperation = "source-in";
    tctx.fillStyle = color;
    tctx.fillRect(0, 0, tw, th);
    tctx.globalCompositeOperation = "source-over";

    ctx.save();
    ctx.globalAlpha = a;
    ctx.drawImage(tintCanvas, dx, dy, dw, dh);
    ctx.restore();
  }

  // 大型多层精密半透明阵营/职业徽章
  function drawWatermarkEmblem(ctx, type, cx, cy, r, ringColor, fgColor, emblemImg, keepOriginal, imgAlpha) {
    ctx.save();
    ctx.fillStyle = ringColor;
    ctx.strokeStyle = ringColor;

    ctx.lineWidth = 3;
    ctx.beginPath();
    ctx.arc(cx, cy, r * 0.94, 0, Math.PI * 2);
    ctx.stroke();

    ctx.lineWidth = 1.6;
    ctx.setLineDash([12, 7]);
    ctx.beginPath();
    ctx.arc(cx, cy, r * 0.80, 0, Math.PI * 2);
    ctx.stroke();
    ctx.setLineDash([]);

    ctx.lineWidth = 2.5;
    for (let k = 0; k < 4; k++) {
      const a = (k * Math.PI) / 2;
      ctx.beginPath();
      ctx.moveTo(cx + Math.cos(a) * (r * 0.86), cy + Math.sin(a) * (r * 0.86));
      ctx.lineTo(cx + Math.cos(a) * (r * 1.04), cy + Math.sin(a) * (r * 1.04));
      ctx.stroke();
    }

    drawEmblemImage(ctx, emblemImg, cx, cy, 156, fgColor, keepOriginal, imgAlpha);
    ctx.restore();
  }

  // 水平 Code 128B 真实一维条形码（带纯白底衬与静区，确保扫码枪与手机可识别）
  function drawBarcode(ctx, x, y, w, h, codeText, color) {
    const modules = window.HKR_CODES
      ? window.HKR_CODES.encodeCode128B(codeText || "HKR-001")
      : [1, 1, 0, 1, 0, 0, 1];
    ctx.save();
    ctx.fillStyle = "#FFFFFF";
    ctx.fillRect(x, y, w, h);

    const quietX = Math.max(8, Math.round(w * 0.055));
    const padY = Math.max(4, Math.round(h * 0.12));
    const drawW = Math.max(40, w - quietX * 2);
    const drawH = Math.max(12, h - padY * 2);
    const modW = drawW / modules.length;

    ctx.fillStyle = "#111827";
    let idx = 0;
    while (idx < modules.length) {
      if (modules[idx] === 1) {
        const start = idx;
        while (idx < modules.length && modules[idx] === 1) idx++;
        const x0 = x + quietX + start * modW;
        const x1 = x + quietX + idx * modW;
        ctx.fillRect(x0, y + padY, Math.max(1, x1 - x0), drawH);
      } else {
        idx++;
      }
    }
    ctx.restore();
  }

  // 竖向 Code 128B 真实一维条形码（原版方舟通行证左下白板标志性元素）
  function drawVerticalBarcode(ctx, x, y, w, h, codeText, color) {
    const modules = window.HKR_CODES
      ? window.HKR_CODES.encodeCode128B(codeText || "HKR-001")
      : [1, 1, 0, 1, 0, 0, 1];
    const quietY = Math.max(14, Math.round(h * 0.06));
    const drawH = Math.max(60, h - quietY * 2);
    const modH = drawH / modules.length;

    ctx.save();
    ctx.fillStyle = color || "#111827";
    let idx = 0;
    while (idx < modules.length) {
      if (modules[idx] === 1) {
        const start = idx;
        while (idx < modules.length && modules[idx] === 1) idx++;
        const y0 = y + quietY + start * modH;
        const y1 = y + quietY + idx * modH;
        ctx.fillRect(x, y0, w, Math.max(1, y1 - y0));
      } else {
        idx++;
      }
    }
    ctx.restore();
  }

  // 标准 ISO/IEC 18004 真实可扫描 QR 二维码（自动适配纠错与静区）
  function drawRealQR(ctx, x, y, size, qrText) {
    const qr = window.HKR_CODES
      ? window.HKR_CODES.generateQRMatrix(qrText, "M")
      : { size: 21, modules: [] };

    ctx.save();
    ctx.fillStyle = "#FFFFFF";
    ctx.fillRect(x, y, size, size);

    const quietMods = 2;
    const totalMods = qr.size + quietMods * 2;
    const modSize = size / totalMods;
    const gridOriginX = x + quietMods * modSize;
    const gridOriginY = y + quietMods * modSize;

    ctx.fillStyle = "#111827";
    for (let r = 0; r < qr.size; r++) {
      const row = qr.modules[r];
      if (!row) continue;
      const y0 = Math.floor(gridOriginY + r * modSize);
      const y1 = Math.floor(gridOriginY + (r + 1) * modSize);
      const rh = Math.max(1, y1 - y0);
      let c = 0;
      while (c < qr.size) {
        if (row[c] === 1) {
          const startC = c;
          while (c < qr.size && row[c] === 1) c++;
          const x0 = Math.floor(gridOriginX + startC * modSize);
          const x1 = Math.floor(gridOriginX + c * modSize);
          ctx.fillRect(x0, y0, Math.max(1, x1 - x0), rh);
        } else {
          c++;
        }
      }
    }
    ctx.restore();
  }

  function drawCroppedPortrait(ctx, img, clipX, clipY, clipW, clipH, frameX, frameY, frameW, frameH, portraitState) {
    ctx.save();
    ctx.beginPath();
    ctx.rect(clipX, clipY, clipW, clipH);
    ctx.clip();

    if (img && img.naturalWidth > 0) {
      const iw = img.naturalWidth;
      const ih = img.naturalHeight;
      const baseScale = Math.max(frameW / iw, frameH / ih);
      const userScale = portraitState.scale || 1.0;
      const finalScale = baseScale * userScale;
      const drawW = iw * finalScale;
      const drawH = ih * finalScale;
      const dx = frameX + (frameW - drawW) / 2 + (portraitState.offsetX || 0) * (frameW / 100);
      const dy = frameY + (frameH - drawH) / 2 + (portraitState.offsetY || 0) * (frameH / 100);
      ctx.drawImage(img, dx, dy, drawW, drawH);
    }
    ctx.restore();
  }

  function fitText(ctx, text, maxW, startPx, minPx, weight, family) {
    let size = startPx;
    while (size > minPx) {
      ctx.font = `${weight} ${size}px ${family}`;
      if (ctx.measureText(text).width <= maxW) break;
      size -= 1;
    }
    return size;
  }

  function drawTechCorners(ctx, x, y, w, h, len, lw, color) {
    ctx.save();
    ctx.strokeStyle = color;
    ctx.lineWidth = lw;
    ctx.beginPath();
    ctx.moveTo(x, y + len); ctx.lineTo(x, y); ctx.lineTo(x + len, y);
    ctx.moveTo(x + w - len, y); ctx.lineTo(x + w, y); ctx.lineTo(x + w, y + len);
    ctx.moveTo(x, y + h - len); ctx.lineTo(x, y + h); ctx.lineTo(x + len, y + h);
    ctx.moveTo(x + w - len, y + h); ctx.lineTo(x + w, y + h); ctx.lineTo(x + w, y + h - len);
    ctx.stroke();
    ctx.restore();
  }

  function drawBrandSeal(ctx, x, y, fgColor, emblemImg, keepOriginal) {
    ctx.save();
    ctx.fillStyle = fgColor;
    ctx.strokeStyle = fgColor;

    chamferRectPath(ctx, x, y + 6, 36, 36, 7, 0, 7, 0);
    ctx.lineWidth = 2;
    ctx.stroke();
    drawEmblemImage(ctx, emblemImg, x + 18, y + 24, 24, fgColor, keepOriginal, 1);

    ctx.font = `900 18px ${FONT_COND}`;
    ctx.fillText("HIKARI", x + 44, y + 25);
    ctx.font = `700 10px ${FONT_MONO}`;
    ctx.fillText("光 // PASS", x + 44, y + 40);
    ctx.restore();
  }

  function drawBadgePrintGuides(ctx, w, h, bleedPx, holeY) {
    ctx.save();
    ctx.strokeStyle = "rgba(239, 68, 68, 0.80)";
    ctx.lineWidth = 1.6;
    ctx.setLineDash([9, 6]);
    ctx.strokeRect(bleedPx, bleedPx, w - bleedPx * 2, h - bleedPx * 2);

    if (holeY > 0) {
      ctx.beginPath();
      ctx.arc(w / 2, holeY, 14, 0, Math.PI * 2);
      ctx.stroke();
    }

    ctx.setLineDash([]);
    ctx.fillStyle = "rgba(239, 68, 68, 0.92)";
    ctx.font = `700 12px ${FONT_MONO}`;
    ctx.fillText("TRIM LINE (2mm BLEED)", bleedPx + 10, bleedPx + 16);
    ctx.restore();
  }

  // ==========================================================================
  // 1. 干员通行证：1:1 复刻朝陇山明日方舟通行认证 (590 x 1180 逻辑坐标系)
  //    升级：3 段斜向渐变底板 + 右下径向光泽 + 斜向亚克力高光带 + 侧轨深色可定制
  // ==========================================================================
  function renderArknightsPass(ctx, w, h, state, img, options) {
    const isPrint = Boolean(options && options.isPrint);
    const showGuides = Boolean(options && options.showGuides);
    const bleed = isPrint ? 24 : 0; // 2mm @ 300DPI = 24px
    const scale = (w - bleed * 2) / 590;
    const bleedL = bleed / scale;

    const theme = state.theme;
    const custom = state.custom || {};
    const accent = custom.accent || theme.accent || "#0D8A86";
    const gradStart = custom.accent ? mixHex(accent, "#000000", 0.35) : (theme.gradStart || mixHex(accent, "#000000", 0.35));
    const gradEnd = custom.sheen || (custom.accent ? mixHex(accent, "#FFFFFF", 0.32) : (theme.gradEnd || mixHex(accent, "#FFFFFF", 0.30)));
    const sheen = custom.sheen || theme.sheen || "#99F6E4";
    const bg = theme.bg || "#F3F5F8";
    const dark = custom.dark || theme.dark || "#0E1014";

    const railInk = isLightColor(dark) ? "#121316" : "#FFFFFF";
    const lightBase = isLightColor(accent) && isLightColor(gradEnd);
    const fg = lightBase ? "#121316" : "#FFFFFF";
    const fgSoft = lightBase ? "rgba(18,19,22,0.78)" : "rgba(255,255,255,0.88)";
    const fgFaint = lightBase ? "rgba(18,19,22,0.52)" : "rgba(255,255,255,0.62)";
    const watermarkColor = lightBase ? "rgba(18,19,22,0.16)" : "rgba(255,255,255,0.23)";

    ctx.clearRect(0, 0, w, h);
    ctx.save();
    ctx.translate(bleed, bleed);
    ctx.scale(scale, scale);

    if (!isPrint) {
      tracePassOuterPath(ctx);
      ctx.clip();
    }

    // 1. 满版浅冷底色
    ctx.fillStyle = bg;
    ctx.fillRect(-bleedL, -bleedL, 590 + bleedL * 2, 1180 + bleedL * 2);

    // 2. 上半区满版立绘层
    drawCroppedPortrait(
      ctx,
      img,
      -bleedL,
      -bleedL,
      556 + bleedL,
      688 + bleedL,
      -bleedL,
      -bleedL,
      552 + bleedL * 2,
      686 + bleedL * 2,
      state.portrait
    );

    const leftVig = ctx.createLinearGradient(0, 0, 114, 0);
    leftVig.addColorStop(0, "rgba(12, 18, 28, 0.24)");
    leftVig.addColorStop(1, "rgba(12, 18, 28, 0)");
    ctx.fillStyle = leftVig;
    ctx.fillRect(-bleedL, -bleedL, 114 + bleedL, 686 + bleedL);

    // 3. 左上角深色 L 型结构块 (受 dark 定制色驱动)
    ctx.fillStyle = dark;
    ctx.beginPath();
    ctx.moveTo(91, -bleedL);
    ctx.lineTo(158, -bleedL);
    ctx.lineTo(158, 31);
    ctx.lineTo(121, 31);
    ctx.lineTo(121, 64);
    ctx.lineTo(91, 64);
    ctx.closePath();
    ctx.fill();

    // 4. 左侧巨型 90° 竖排压缩体白字
    const vertText = (state.brandVertical || "HIKARI  STUDIO").toUpperCase();
    ctx.save();
    ctx.translate(22, 84);
    ctx.rotate(Math.PI / 2);
    ctx.scale(0.84, 1);
    const vPx = fitText(ctx, vertText, 575 / 0.84, 72, 34, "800", FONT_COND);
    ctx.font = `800 ${vPx}px ${FONT_COND}`;
    ctx.fillStyle = "#FFFFFF";
    ctx.shadowColor = "rgba(10, 16, 28, 0.38)";
    ctx.shadowBlur = 5;
    ctx.shadowOffsetX = 2;
    ctx.shadowOffsetY = 2;
    ctx.fillText(vertText, 0, 0);
    ctx.restore();

    // 5. 下半部立体三段斜向渐变底板 + 径向光泽 + 斜向亚克力高光带
    ctx.save();
    ctx.beginPath();
    ctx.rect(-bleedL, 685, 590 + bleedL * 2, 495 + bleedL);
    ctx.clip();

    const mainGrad = ctx.createLinearGradient(99, 685, 590, 1180);
    mainGrad.addColorStop(0, gradStart);
    mainGrad.addColorStop(0.46, accent);
    mainGrad.addColorStop(1, gradEnd);
    ctx.fillStyle = mainGrad;
    ctx.fillRect(-bleedL, 685, 590 + bleedL * 2, 495 + bleedL);

    const radGlow = ctx.createRadialGradient(540, 1130, 10, 540, 1130, 380);
    radGlow.addColorStop(0, hexToRgba(sheen, 0.36));
    radGlow.addColorStop(0.65, hexToRgba(sheen, 0.10));
    radGlow.addColorStop(1, hexToRgba(sheen, 0));
    ctx.fillStyle = radGlow;
    ctx.fillRect(-bleedL, 685, 590 + bleedL * 2, 495 + bleedL);

    // 45° 亚克力斜向微高光带
    ctx.fillStyle = "rgba(255, 255, 255, 0.07)";
    ctx.beginPath();
    ctx.moveTo(150, 1180 + bleedL);
    ctx.lineTo(445, 685);
    ctx.lineTo(545, 685);
    ctx.lineTo(250, 1180 + bleedL);
    ctx.closePath();
    ctx.fill();

    if (state.showContour) {
      const passContourStroke = lightBase ? "rgba(18, 19, 22, 0.32)" : "rgba(255, 255, 255, 0.32)";
      drawContourOverlay(ctx, 99, 685, 491 + bleedL, 495 + bleedL, `${state.serial}-${state.charName}`, passContourStroke, 1.3);
    }
    ctx.restore();

    // 6. 右侧工业侧轨 + 金蓝横纹角标 + 像素阶梯 + 底部斜楔 (受 dark 驱动)
    ctx.save();
    ctx.beginPath();
    ctx.moveTo(549, -bleedL);
    ctx.lineTo(590 + bleedL, -bleedL);
    ctx.lineTo(590 + bleedL, 66);
    ctx.lineTo(549, 107);
    ctx.closePath();
    ctx.clip();

    const goldGrad = ctx.createLinearGradient(0, 0, 0, 107);
    goldGrad.addColorStop(0, "#9CC0EA");
    goldGrad.addColorStop(0.24, "#D7DCE4");
    goldGrad.addColorStop(0.52, "#C9A434");
    goldGrad.addColorStop(1, "#8D6D16");
    ctx.fillStyle = goldGrad;
    ctx.fillRect(549, -bleedL, 41 + bleedL, 107 + bleedL);

    ctx.fillStyle = "rgba(15, 23, 42, 0.28)";
    for (let sy = -bleedL; sy < 108; sy += 3) {
      ctx.fillRect(549, sy, 41 + bleedL, 1);
    }
    ctx.restore();

    ctx.fillStyle = dark;
    ctx.beginPath();
    ctx.moveTo(549, 107);
    ctx.lineTo(590 + bleedL, 66);
    ctx.lineTo(590 + bleedL, 739 + bleedL);
    ctx.lineTo(549, 698);
    ctx.closePath();
    ctx.fill();

    ctx.fillRect(519, 626, 30, 59);
    ctx.fillRect(482, 654, 37, 31);

    ctx.save();
    ctx.strokeStyle = railInk;
    ctx.lineWidth = 2.6;
    ctx.lineCap = "square";
    ctx.lineJoin = "miter";
    [172, 182, 192, 202, 248].forEach((cy) => {
      ctx.beginPath();
      ctx.moveTo(562 - 10, cy);
      ctx.lineTo(562, cy + 7);
      ctx.lineTo(562 + 10, cy);
      ctx.stroke();
    });
    ctx.restore();

    ctx.save();
    ctx.translate(557, 456);
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = isLightColor(dark) ? "rgba(18,19,22,0.88)" : "rgba(255,255,255,0.92)";
    ctx.font = `700 11.5px ${FONT_MONO}`;
    ctx.fillText("HIKARI STUDIO INC.", 0, 0);
    ctx.restore();

    // 7. 左下竖向白底条形码区 (真实 Code 128B 编码证件编号) + 霓虹渐变带
    ctx.fillStyle = "#FFFFFF";
    ctx.fillRect(-bleedL, 685, 89 + bleedL, 495 + bleedL);

    drawVerticalBarcode(ctx, 2, 704, 58, 464, state.serial || "HKR-001", "#111827");

    ctx.save();
    ctx.translate(73, 965);
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = "#1E293B";
    ctx.font = `700 10.5px ${FONT_MONO}`;
    ctx.fillText(`HIKARI - ${(state.serial || "HKR-001").toUpperCase()}`, 0, 0);
    ctx.restore();

    const neonGrad = ctx.createLinearGradient(0, 685, 0, 1180);
    neonGrad.addColorStop(0, "#159CF2");
    neonGrad.addColorStop(0.38, "#4886D8");
    neonGrad.addColorStop(0.70, "#9C62B5");
    neonGrad.addColorStop(1, "#ED4185");
    ctx.fillStyle = neonGrad;
    ctx.fillRect(89, 685, 10, 495 + bleedL);

    // 8. 中央大型半透明职业/自定义徽章 + 45° 细斜线
    drawWatermarkEmblem(
      ctx,
      state.emblem || "caster",
      355,
      955,
      112,
      watermarkColor,
      fg,
      state.emblemImg,
      Boolean(state.emblemKeepOriginal),
      state.emblemKeepOriginal ? 0.30 : 0.24
    );

    ctx.save();
    ctx.strokeStyle = fgSoft;
    ctx.lineWidth = 1.8;
    ctx.beginPath();
    ctx.moveTo(116, 974);
    ctx.lineTo(253, 837);
    ctx.stroke();
    ctx.restore();

    // 9. 右下核心排版区（带轻度清晰投影防亮尾色冲淡）
    ctx.save();
    if (!lightBase) {
      ctx.shadowColor = "rgba(0, 0, 0, 0.20)";
      ctx.shadowBlur = 3;
      ctx.shadowOffsetY = 1;
    }

    const enMain = (state.codename || "HIKARI // UNIT").toUpperCase();
    ctx.save();
    ctx.translate(114, 748);
    ctx.scale(0.85, 1);
    const enPx = fitText(ctx, enMain, 444 / 0.85, 56, 26, "800", FONT_COND);
    ctx.font = `800 ${enPx}px ${FONT_COND}`;
    ctx.fillStyle = fg;
    ctx.fillText(enMain, 0, 0);
    ctx.restore();

    ctx.fillStyle = fgSoft;
    ctx.fillRect(116, 761, 456, 1.5);

    ctx.fillStyle = fg;
    ctx.font = `700 12.5px ${FONT_MONO}`;
    ctx.fillText(`HIKARI - ${(state.serial || "HKR-001").toUpperCase()}`, 116, 777);

    ctx.fillStyle = fgFaint;
    ctx.fillRect(116, 785, 456, 1.2);

    ctx.fillStyle = fg;
    ctx.font = `700 15px ${FONT_MONO}`;
    ctx.fillText("OPERATOR", 116, 814);

    const rightTitle = state.charName || "哈基米";
    const rtPx = fitText(ctx, rightTitle, 326, 26, 15, "800", FONT_SANS);
    ctx.font = `800 ${rtPx}px ${FONT_SANS}`;
    const rtW = ctx.measureText(rightTitle).width;
    ctx.fillStyle = fg;
    ctx.fillText(rightTitle, 570 - rtW, 816);

    ctx.fillStyle = fg;
    ctx.fillRect(116, 1084, 241, 16);

    const line1Text = state.quote || "Ready to assist.";
    const l1Px = fitText(ctx, line1Text, 328, 15.5, 11, "600", FONT_SANS);
    ctx.fillStyle = fg;
    ctx.font = `600 ${l1Px}px ${FONT_SANS}`;
    ctx.fillText(line1Text, 116, 1124);

    const line2Text = (state.division || "HIKARI STUDIO // PASS").toUpperCase();
    const l2Px = fitText(ctx, line2Text, 328, 13, 10, "700", FONT_SANS);
    ctx.fillStyle = fgSoft;
    ctx.font = `700 ${l2Px}px ${FONT_SANS}`;
    ctx.fillText(line2Text, 116, 1145);

    ctx.fillStyle = fgSoft;
    ctx.font = `700 12px ${FONT_MONO}`;
    ctx.fillText("@HIKARI_STUDIO", 116, 1165);

    drawBrandSeal(ctx, 458, 1112, fg, state.emblemImg, Boolean(state.emblemKeepOriginal));

    // 9g. 可选可扫描真实二维码（默认关闭，开启后置于印章正上方）
    if (state.showPassQr) {
      ctx.save();
      ctx.shadowColor = "rgba(0, 0, 0, 0.24)";
      ctx.shadowBlur = 8;
      ctx.shadowOffsetY = 2;
      drawRealQR(ctx, 480, 1006, 90, state.qrText);
      ctx.restore();
    }
    ctx.restore();

    // 10. 电子版三孔挂槽镂空 + 轮廓描边
    if (!isPrint && state.showHole) {
      ctx.save();
      ctx.globalCompositeOperation = "destination-out";
      tracePassHoles(ctx);
      ctx.fill();
      ctx.restore();

      ctx.save();
      ctx.strokeStyle = "rgba(15, 23, 42, 0.28)";
      ctx.lineWidth = 1.6;
      tracePassHoles(ctx);
      ctx.stroke();
      ctx.restore();
    }

    if (!isPrint) {
      ctx.save();
      ctx.strokeStyle = "rgba(15, 23, 42, 0.24)";
      ctx.lineWidth = 2;
      tracePassOuterPath(ctx);
      ctx.stroke();
      ctx.restore();
    }

    // 11. 印刷版刀版与三孔参考线
    if (isPrint && showGuides) {
      ctx.save();
      ctx.strokeStyle = "rgba(236, 72, 153, 0.88)";
      ctx.lineWidth = 1.6;
      ctx.setLineDash([8, 5]);
      tracePassOuterPath(ctx);
      ctx.stroke();
      tracePassHoles(ctx);
      ctx.stroke();
      ctx.setLineDash([]);
      ctx.fillStyle = "rgba(236, 72, 153, 0.95)";
      ctx.font = `700 11px ${FONT_MONO}`;
      ctx.fillText("CUTLINE 50x100mm (2mm BLEED)", 8, -7);
      ctx.restore();
    }

    ctx.restore();
  }

  // ==========================================================================
  // 2. 人员工牌（竖版）：标准 CR80 竖版工业工牌 (900x1426 / 印刷 685x1058)
  //    采用与横版工牌一致的终末地工业 HUD 视觉语言与全色区自定义系统
  // ==========================================================================
  function renderEndfieldVerticalCard(ctx, w, h, state, img, options) {
    const isPrint = Boolean(options && options.isPrint);
    const showGuides = Boolean(options && options.showGuides);
    const bleed = isPrint ? Math.round(w * (2 / 58)) : 0;

    ctx.clearRect(0, 0, w, h);

    const p = resolveBadgePalette(state.theme, state.custom);
    const ix = bleed;
    const iy = bleed;
    const iw = w - bleed * 2;
    const ih = h - bleed * 2;

    ctx.save();
    if (!isPrint) {
      chamferRectPath(ctx, 0, 0, w, h, Math.round(w * 0.036));
      ctx.clip();
    }

    // 1. 底板底色 + 坐标点阵 + 竖向极淡 ENDFIELD 工程水印
    ctx.fillStyle = p.bg;
    ctx.fillRect(0, 0, w, h);

    drawDotGrid(ctx, ix + 18, iy + 18, iw - 36, ih - 36, Math.round(w * 0.044), p.dot);

    ctx.save();
    ctx.translate(ix + Math.round(iw * 0.92), iy + Math.round(ih * 0.20));
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = p.isDarkSurface ? "rgba(255, 255, 255, 0.035)" : "rgba(15, 23, 42, 0.04)";
    ctx.font = `900 ${Math.round(w * 0.21)}px ${FONT_MONO}`;
    ctx.fillText("ENDFIELD", 0, 0);
    ctx.restore();

    // 2. 顶部双层结构顶栏 (受 p.dark 驱动；挂绳孔在上半层，公司名称在下半层，绝不碰撞)
    const topH = Math.round(ih * 0.122);
    ctx.fillStyle = p.dark;
    ctx.fillRect(0, 0, w, iy + topH);

    if (state.showContour) {
      drawContourOverlay(ctx, 0, 0, w, iy + topH, `HDR-${state.staffId}`, hexToRgba(p.accent, 0.45), 1.3);
    }

    // 顶栏下沿强调亮边
    ctx.fillStyle = p.accent;
    ctx.fillRect(0, iy + topH - 4, w, 4);

    // 上半层左侧切角主标块
    const leadW = Math.round(iw * 0.27);
    const row1H = Math.round(topH * 0.54);
    ctx.save();
    ctx.beginPath();
    ctx.moveTo(0, 0);
    ctx.lineTo(ix + leadW, 0);
    ctx.lineTo(ix + leadW - Math.round(row1H * 0.45), iy + row1H);
    ctx.lineTo(0, iy + row1H);
    ctx.closePath();
    ctx.fillStyle = p.accent;
    ctx.fill();
    if (state.showContour) {
      ctx.clip();
      const leadStroke = isLightColor(p.accent) ? "rgba(17, 19, 23, 0.48)" : "rgba(255, 255, 255, 0.48)";
      drawContourOverlay(ctx, 0, 0, ix + leadW, iy + row1H, `LEAD-${state.staffId}`, leadStroke, 1.2);
    }
    ctx.restore();

    ctx.fillStyle = p.accentInk;
    ctx.font = `800 ${Math.round(w * 0.030)}px ${FONT_MONO}`;
    ctx.fillText("HKR // TALOS", ix + Math.round(iw * 0.032), iy + Math.round(row1H * 0.66));

    // 上半层右上警示斜纹
    const hazW = Math.round(iw * 0.16);
    drawHazardStripes(
      ctx,
      ix + iw - hazW - Math.round(iw * 0.038),
      iy + Math.round(row1H * 0.24),
      hazW,
      Math.round(row1H * 0.56),
      6,
      p.accent,
      isLightColor(p.dark) ? "rgba(15,23,42,0.14)" : "rgba(255,255,255,0.12)"
    );

    // 上半层居中挂绳胶囊孔（仅电子版）
    const holeY = iy + Math.round(row1H * 0.52);
    if (!isPrint && state.showHole) {
      ctx.fillStyle = p.bg;
      roundRectPath(
        ctx,
        w * 0.5 - Math.round(w * 0.088),
        holeY - Math.round(ih * 0.011),
        Math.round(w * 0.176),
        Math.round(ih * 0.022),
        Math.round(ih * 0.011)
      );
      ctx.fill();
      ctx.strokeStyle = p.border;
      ctx.lineWidth = 1.5;
      ctx.stroke();
    }

    // 顶栏下半层：公司/组织名称 + 右侧标准编码
    const compY = iy + Math.round(topH * 0.82);
    const padX = Math.round(iw * 0.062);
    const compText = state.company || "宇宙摸鱼研究院";
    const compPx = fitText(ctx, compText, iw * 0.66, Math.round(w * 0.036), Math.round(w * 0.024), "800", FONT_SANS);
    ctx.fillStyle = p.darkInk;
    ctx.font = `800 ${compPx}px ${FONT_SANS}`;
    ctx.fillText(compText, ix + padX, compY);

    ctx.fillStyle = isLightColor(p.dark) ? "rgba(15,23,42,0.65)" : "rgba(255,255,255,0.68)";
    ctx.font = `700 ${Math.round(w * 0.022)}px ${FONT_MONO}`;
    const secTag = "ID-CARD // CR80";
    ctx.fillText(secTag, ix + iw - padX - ctx.measureText(secTag).width, compY - 2);

    // 3. 中上部居中证件立绘仓（经典 4:5 竖长证件比例 + 左右对称工业侧翼刻度）
    const portW = Math.round(iw * 0.48);
    const portX = ix + Math.round((iw - portW) / 2);
    const portY = iy + topH + Math.round(ih * 0.022);
    const portH = Math.round(ih * 0.382);

    // 左侧翼与右侧翼工业刻度与微缩坐标装饰
    ctx.save();
    const rulerColor = p.isDarkSurface ? "rgba(255,255,255,0.16)" : "rgba(15,23,42,0.18)";
    ctx.strokeStyle = rulerColor;
    ctx.lineWidth = 1.4;
    const leftRulerX = portX - 24;
    const rightRulerX = portX + portW + 24;
    ctx.beginPath();
    ctx.moveTo(leftRulerX, portY + 12);
    ctx.lineTo(leftRulerX, portY + portH - 12);
    ctx.moveTo(rightRulerX, portY + 12);
    ctx.lineTo(rightRulerX, portY + portH - 12);
    for (let ty = portY + 20, stepIdx = 0; ty <= portY + portH - 20; ty += 18, stepIdx++) {
      const tickLen = stepIdx % 4 === 0 ? 11 : 5;
      ctx.moveTo(leftRulerX - tickLen, ty);
      ctx.lineTo(leftRulerX, ty);
      ctx.moveTo(rightRulerX, ty);
      ctx.lineTo(rightRulerX + tickLen, ty);
    }
    ctx.stroke();

    // 左侧翼微标 + 竖排坐标
    ctx.fillStyle = p.dark;
    ctx.fillRect(ix + padX, portY + 12, 22, 6);
    ctx.fillStyle = p.accent;
    ctx.fillRect(ix + padX, portY + 22, 12, 4);

    ctx.save();
    ctx.translate(ix + padX + 12, portY + portH - 18);
    ctx.rotate(-Math.PI / 2);
    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(w * 0.017)}px ${FONT_MONO}`;
    ctx.fillText("PORTRAIT // 4:5 RATIO", 0, 0);
    ctx.restore();

    // 右侧翼状态指示 + 竖排标尺
    ctx.fillStyle = p.accent;
    ctx.fillRect(ix + iw - padX - 10, portY + 12, 10, 10);
    ctx.save();
    ctx.translate(ix + iw - padX - 10, portY + 42);
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(w * 0.017)}px ${FONT_MONO}`;
    ctx.fillText("STATUS // VERIFIED", 0, 0);
    ctx.restore();
    ctx.restore();

    ctx.fillStyle = p.isDarkSurface ? "rgba(0,0,0,0.45)" : "rgba(15,23,42,0.10)";
    chamferRectPath(ctx, portX + 6, portY + 6, portW, portH, 18, 0, 18, 0);
    ctx.fill();

    ctx.save();
    chamferRectPath(ctx, portX, portY, portW, portH, 18, 0, 18, 0);
    ctx.clip();
    ctx.fillStyle = "#FFFFFF";
    ctx.fillRect(portX, portY, portW, portH);
    drawCroppedPortrait(ctx, img, portX, portY, portW, portH, portX, portY, portW, portH, state.portrait);

    // 左上角 HUD 摄影机标识 (受 p.dark 驱动)
    const camW = Math.round(portW * 0.56);
    const camH = Math.round(ih * 0.029);
    ctx.fillStyle = hexToRgba(p.dark, 0.88);
    ctx.fillRect(portX, portY, camW, camH);
    ctx.fillStyle = p.accent;
    ctx.fillRect(portX + 10, portY + Math.round(camH * 0.36), 8, 8);
    ctx.fillStyle = p.darkInk;
    ctx.font = `700 ${Math.round(w * 0.022)}px ${FONT_MONO}`;
    ctx.fillText("CAM_01 // LIVE", portX + 24, portY + Math.round(camH * 0.68));

    // 底部工号压条 (受 p.dark 驱动)
    const pFootH = Math.round(ih * 0.041);
    ctx.fillStyle = hexToRgba(p.dark, 0.92);
    ctx.fillRect(portX, portY + portH - pFootH, portW, pFootH);
    ctx.fillStyle = p.accent;
    ctx.fillRect(portX, portY + portH - pFootH, 6, pFootH);
    ctx.fillStyle = p.darkInk;
    ctx.font = `700 ${Math.round(w * 0.025)}px ${FONT_MONO}`;
    ctx.fillText(`UID // ${state.staffId || "HKR-0404"}`, portX + 16, portY + portH - Math.round(pFootH * 0.32));
    ctx.restore();

    ctx.strokeStyle = p.border;
    ctx.lineWidth = 2;
    chamferRectPath(ctx, portX, portY, portW, portH, 18, 0, 18, 0);
    ctx.stroke();
    drawTechCorners(ctx, portX - 6, portY - 6, portW + 12, portH + 12, 16, 3.5, p.accent);

    // 4. 核心身份识别区
    const rx = ix + padX;
    const rw = iw - padX * 2;
    const idY = portY + portH + Math.round(ih * 0.022);

    const embSize = Math.round(iw * 0.112);
    ctx.fillStyle = p.dark;
    chamferRectPath(ctx, rx + rw - embSize, idY, embSize, embSize, 12, 0, 12, 0);
    ctx.fill();
    drawEmblemImage(ctx, state.emblemImg, rx + rw - embSize / 2, idY + embSize / 2, embSize * 0.68, p.accent, Boolean(state.emblemKeepOriginal), 1);

    const jobEnText = (state.jobEn || "CHIEF SLACKER ARCHITECT").toUpperCase();
    const jobEnPx = fitText(ctx, `// ${jobEnText}`, rw - embSize - 20, Math.round(w * 0.025), Math.round(w * 0.018), "700", FONT_MONO);
    ctx.fillStyle = p.muted;
    ctx.font = `700 ${jobEnPx}px ${FONT_MONO}`;
    ctx.fillText(`// ${jobEnText}`, rx, idY + Math.round(ih * 0.017));

    const nameText = state.name || "哈基米";
    const namePx = fitText(ctx, nameText, rw - embSize - 24, Math.round(w * 0.084), Math.round(w * 0.048), "900", FONT_SANS);
    ctx.fillStyle = p.ink;
    ctx.font = `900 ${namePx}px ${FONT_SANS}`;
    ctx.fillText(nameText, rx, idY + Math.round(ih * 0.065));

    // 通栏 45° 切角强调色职务横幅
    const barY = idY + Math.round(ih * 0.084);
    const barH = Math.round(ih * 0.056);
    ctx.save();
    chamferRectPath(ctx, rx, barY, rw, barH, 0, 16, 0, 16);
    ctx.fillStyle = p.accent;
    ctx.fill();
    if (state.showContour) {
      ctx.clip();
      const barStroke = isLightColor(p.accent) ? "rgba(17, 19, 23, 0.48)" : "rgba(255, 255, 255, 0.48)";
      drawContourOverlay(ctx, rx, barY, rw, barH, `BAR-${state.staffId}-${state.jobTitle}`, barStroke, 1.3);
    }
    ctx.restore();

    ctx.fillStyle = p.dark;
    ctx.fillRect(rx, barY, 10, barH);

    const jobText = state.jobTitle || "首席电子哈基米架构师";
    const jobPx = fitText(ctx, jobText, rw - 104, Math.round(w * 0.043), Math.round(w * 0.026), "900", FONT_SANS);
    ctx.fillStyle = p.accentInk;
    ctx.font = `900 ${jobPx}px ${FONT_SANS}`;
    ctx.fillText(jobText, rx + 24, barY + barH * 0.64);

    ctx.font = `800 ${Math.round(w * 0.034)}px ${FONT_MONO}`;
    const arrows = ">>>";
    ctx.fillText(arrows, rx + rw - 20 - ctx.measureText(arrows).width, barY + barH * 0.63);

    // 5. 双栏模块化数据卡 + 终端签名栏
    const gridY = barY + barH + Math.round(ih * 0.015);
    const cardGap = Math.round(rw * 0.032);
    const halfW = (rw - cardGap) / 2;
    const modH = Math.round(ih * 0.082);

    const drawHudModule = (mx, my, mw, mh, label, val, highlightAccent) => {
      ctx.fillStyle = p.panel;
      chamferRectPath(ctx, mx, my, mw, mh, 10, 0, 10, 0);
      ctx.fill();
      ctx.strokeStyle = p.border;
      ctx.lineWidth = 1.5;
      ctx.stroke();

      ctx.fillStyle = p.muted;
      ctx.font = `700 ${Math.round(w * 0.021)}px ${FONT_MONO}`;
      ctx.fillText(label, mx + 14, my + Math.round(mh * 0.34));

      const vPx = fitText(ctx, val, mw - 28, Math.round(w * 0.035), Math.round(w * 0.021), "800", FONT_SANS);
      ctx.fillStyle = highlightAccent ? p.accent : p.ink;
      ctx.font = `800 ${vPx}px ${FONT_SANS}`;
      ctx.fillText(val, mx + 14, my + Math.round(mh * 0.77));
    };

    drawHudModule(rx, gridY, halfW, modH, "DIVISION // 所属部门", state.department || "多模态整活部", false);
    drawHudModule(rx + halfW + cardGap, gridY, halfW, modH, "CLEARANCE // 权限等级", "CLASS-S // VERIFIED", p.isDarkSurface);

    const mottoY = gridY + modH + Math.round(ih * 0.014);
    const mottoH = Math.round(ih * 0.076);
    ctx.fillStyle = p.panel;
    chamferRectPath(ctx, rx, mottoY, rw, mottoH, 0, 12, 0, 12);
    ctx.fill();
    ctx.strokeStyle = p.border;
    ctx.lineWidth = 1.5;
    ctx.stroke();

    ctx.fillStyle = p.accent;
    ctx.fillRect(rx, mottoY, 6, mottoH);

    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(w * 0.020)}px ${FONT_MONO}`;
    ctx.fillText("TERMINAL LOG // 个人签名", rx + 18, mottoY + Math.round(mottoH * 0.34));

    const mottoText = state.motto || "只要跑得够快，Bug 就追不上我";
    const mPx = fitText(ctx, mottoText, rw - 36, Math.round(w * 0.032), Math.round(w * 0.020), "700", FONT_SANS);
    ctx.fillStyle = p.ink;
    ctx.font = `700 ${mPx}px ${FONT_SANS}`;
    ctx.fillText(mottoText, rx + 18, mottoY + Math.round(mottoH * 0.77));

    // 6. 底部真实 Code 128B 条形码 + 大尺寸真实可扫 QR 二维码
    const footH = Math.round(ih * 0.080);
    const footY = iy + ih - footH - Math.round(ih * 0.024);
    const qrSize = footH;

    drawRealQR(ctx, rx + rw - qrSize, footY, qrSize, state.qrText);

    const barcodeH = Math.round(footH * 0.62);
    drawBarcode(ctx, rx, footY + 2, rw - qrSize - 24, barcodeH, state.staffId || "HKR-0404", p.barcode);
    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(w * 0.019)}px ${FONT_MONO}`;
    ctx.fillText(`CODE128 // ${(state.staffId || "HKR-0404").toUpperCase()} · SCAN QR FOR LINK`, rx, footY + footH - 4);

    if (!isPrint) {
      ctx.strokeStyle = p.isDarkSurface ? hexToRgba(p.accent, 0.38) : p.border;
      ctx.lineWidth = 3;
      chamferRectPath(ctx, 1.5, 1.5, w - 3, h - 3, Math.round(w * 0.036));
      ctx.stroke();
    }

    ctx.restore();

    if (isPrint && showGuides) {
      drawBadgePrintGuides(ctx, w, h, bleed, holeY);
    }
  }

  // ==========================================================================
  // 3. 人员工牌（横版）：明日方舟：终末地 (ENDFIELD) 工业 HUD 美学
  // ==========================================================================
  function renderEndfieldHorizontalCard(ctx, w, h, state, img, options) {
    const isPrint = Boolean(options && options.isPrint);
    const showGuides = Boolean(options && options.showGuides);
    const bleed = isPrint ? Math.round(h * (2 / 58)) : 0;

    ctx.clearRect(0, 0, w, h);

    const p = resolveBadgePalette(state.theme, state.custom);
    const ix = bleed;
    const iy = bleed;
    const iw = w - bleed * 2;
    const ih = h - bleed * 2;

    ctx.save();
    if (!isPrint) {
      chamferRectPath(ctx, 0, 0, w, h, Math.round(h * 0.042));
      ctx.clip();
    }

    // 1. 底板底色 + 坐标点阵 + 大号背景工程字
    ctx.fillStyle = p.bg;
    ctx.fillRect(0, 0, w, h);

    drawDotGrid(ctx, ix + 18, iy + 18, iw - 36, ih - 36, Math.round(h * 0.05), p.dot);

    ctx.save();
    ctx.fillStyle = p.isDarkSurface ? "rgba(255, 255, 255, 0.035)" : "rgba(15, 23, 42, 0.04)";
    ctx.font = `900 ${Math.round(h * 0.22)}px ${FONT_MONO}`;
    ctx.fillText("ENDFIELD", ix + Math.round(iw * 0.34), iy + Math.round(ih * 0.86));
    ctx.restore();

    // 2. 顶部 HUD 遥测横条（受 p.dark 驱动）
    const topH = Math.round(ih * 0.145);
    ctx.fillStyle = p.dark;
    ctx.fillRect(0, 0, w, iy + topH);

    if (state.showContour) {
      drawContourOverlay(ctx, 0, 0, w, iy + topH, `HDR-${state.staffId}`, hexToRgba(p.accent, 0.45), 1.4);
    }

    // 左上角强调色切角主标块
    const leadW = Math.round(iw * 0.22);
    ctx.save();
    ctx.beginPath();
    ctx.moveTo(0, 0);
    ctx.lineTo(ix + leadW, 0);
    ctx.lineTo(ix + leadW - Math.round(topH * 0.55), iy + topH);
    ctx.lineTo(0, iy + topH);
    ctx.closePath();
    ctx.fillStyle = p.accent;
    ctx.fill();
    if (state.showContour) {
      ctx.clip();
      const leadStroke = isLightColor(p.accent) ? "rgba(17, 19, 23, 0.48)" : "rgba(255, 255, 255, 0.48)";
      drawContourOverlay(ctx, 0, 0, ix + leadW, iy + topH, `LEAD-${state.staffId}`, leadStroke, 1.3);
    }
    ctx.restore();

    ctx.fillStyle = p.accentInk;
    ctx.font = `800 ${Math.round(h * 0.036)}px ${FONT_MONO}`;
    ctx.fillText("HKR // TALOS", ix + Math.round(iw * 0.025), iy + Math.round(topH * 0.62));

    // 挂绳孔（仅电子版展示）
    const holeY = iy + Math.round(topH * 0.5);
    if (!isPrint && state.showHole) {
      ctx.fillStyle = p.bg;
      roundRectPath(ctx, w * 0.5 - Math.round(w * 0.042), holeY - Math.round(h * 0.016), Math.round(w * 0.084), Math.round(h * 0.032), Math.round(h * 0.016));
      ctx.fill();
      ctx.strokeStyle = p.border;
      ctx.lineWidth = 1.5;
      ctx.stroke();
    }

    // 顶部右侧公司名称 + 警示斜纹（严格避开居中挂绳孔）
    const hazW = Math.round(iw * 0.095);
    drawHazardStripes(
      ctx,
      ix + iw - hazW - Math.round(iw * 0.025),
      iy + Math.round(topH * 0.22),
      hazW,
      Math.round(topH * 0.56),
      7,
      p.accent,
      isLightColor(p.dark) ? "rgba(15,23,42,0.14)" : "rgba(255,255,255,0.12)"
    );

    const compRightEdge = ix + iw - hazW - Math.round(iw * 0.045);
    const holeRightGuard = state.showHole && !isPrint ? (w * 0.5 + Math.round(w * 0.042) + 22) : (ix + leadW + 24);
    const compMaxW = Math.max(120, compRightEdge - holeRightGuard);
    const compText = state.company || "宇宙摸鱼研究院";
    const compPx = fitText(ctx, compText, compMaxW, Math.round(h * 0.042), Math.round(h * 0.022), "800", FONT_SANS);
    ctx.fillStyle = p.darkInk;
    ctx.font = `800 ${compPx}px ${FONT_SANS}`;
    const cw = ctx.measureText(compText).width;
    ctx.fillText(compText, compRightEdge - cw, iy + Math.round(topH * 0.64));

    // 3. 左侧切角立绘仓
    const padX = Math.round(iw * 0.038);
    const bodyY = iy + topH + Math.round(ih * 0.055);
    const bodyH = ih - topH - Math.round(ih * 0.11);
    const portW = Math.round(iw * 0.315);
    const portX = ix + padX;
    const portY = bodyY;
    const portH = bodyH;

    ctx.fillStyle = p.isDarkSurface ? "rgba(0,0,0,0.45)" : "rgba(15,23,42,0.10)";
    chamferRectPath(ctx, portX + 6, portY + 6, portW, portH, 20, 0, 20, 0);
    ctx.fill();

    ctx.save();
    chamferRectPath(ctx, portX, portY, portW, portH, 20, 0, 20, 0);
    ctx.clip();
    ctx.fillStyle = "#FFFFFF";
    ctx.fillRect(portX, portY, portW, portH);
    drawCroppedPortrait(ctx, img, portX, portY, portW, portH, portX, portY, portW, portH, state.portrait);

    ctx.fillStyle = hexToRgba(p.dark, 0.88);
    ctx.fillRect(portX, portY, Math.round(portW * 0.56), Math.round(h * 0.048));
    ctx.fillStyle = p.accent;
    ctx.fillRect(portX + 10, portY + Math.round(h * 0.017), 8, 8);
    ctx.fillStyle = p.darkInk;
    ctx.font = `700 ${Math.round(h * 0.024)}px ${FONT_MONO}`;
    ctx.fillText("CAM_01 // LIVE", portX + 26, portY + Math.round(h * 0.034));

    const pFootH = Math.round(h * 0.068);
    ctx.fillStyle = hexToRgba(p.dark, 0.92);
    ctx.fillRect(portX, portY + portH - pFootH, portW, pFootH);
    ctx.fillStyle = p.accent;
    ctx.fillRect(portX, portY + portH - pFootH, 6, pFootH);
    ctx.fillStyle = p.darkInk;
    ctx.font = `700 ${Math.round(h * 0.028)}px ${FONT_MONO}`;
    ctx.fillText(`UID // ${state.staffId || "HKR-0404"}`, portX + 16, portY + portH - Math.round(pFootH * 0.34));
    ctx.restore();

    ctx.strokeStyle = p.border;
    ctx.lineWidth = 2;
    chamferRectPath(ctx, portX, portY, portW, portH, 20, 0, 20, 0);
    ctx.stroke();
    drawTechCorners(ctx, portX - 6, portY - 6, portW + 12, portH + 12, 18, 3.5, p.accent);

    // 4. 右侧终末地终端面板
    const rx = portX + portW + Math.round(iw * 0.042);
    const rw = ix + iw - padX - rx;

    const embSize = Math.round(h * 0.115);
    ctx.fillStyle = p.dark;
    chamferRectPath(ctx, rx + rw - embSize, portY, embSize, embSize, 12, 0, 12, 0);
    ctx.fill();
    drawEmblemImage(ctx, state.emblemImg, rx + rw - embSize / 2, portY + embSize / 2, embSize * 0.68, p.accent, Boolean(state.emblemKeepOriginal), 1);

    const jobEnText = (state.jobEn || "CHIEF SLACKER ARCHITECT").toUpperCase();
    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(h * 0.026)}px ${FONT_MONO}`;
    ctx.fillText(`// ${jobEnText}`, rx, portY + Math.round(h * 0.028));

    const nameText = state.name || "哈基米";
    const namePx = fitText(ctx, nameText, rw - embSize - 24, Math.round(h * 0.105), Math.round(h * 0.052), "900", FONT_SANS);
    ctx.fillStyle = p.ink;
    ctx.font = `900 ${namePx}px ${FONT_SANS}`;
    ctx.fillText(nameText, rx, portY + Math.round(h * 0.125));

    const barY = portY + Math.round(h * 0.165);
    const barH = Math.round(h * 0.115);
    ctx.save();
    chamferRectPath(ctx, rx, barY, rw, barH, 0, 18, 0, 18);
    ctx.fillStyle = p.accent;
    ctx.fill();
    if (state.showContour) {
      ctx.clip();
      const barStroke = isLightColor(p.accent) ? "rgba(17, 19, 23, 0.48)" : "rgba(255, 255, 255, 0.48)";
      drawContourOverlay(ctx, rx, barY, rw, barH, `BAR-${state.staffId}-${state.jobTitle}`, barStroke, 1.4);
    }
    ctx.restore();

    ctx.fillStyle = p.dark;
    ctx.fillRect(rx, barY, 10, barH);

    const jobText = state.jobTitle || "首席带薪摸鱼架构师";
    const jobPx = fitText(ctx, jobText, rw - 110, Math.round(h * 0.052), Math.round(h * 0.028), "900", FONT_SANS);
    ctx.fillStyle = p.accentInk;
    ctx.font = `900 ${jobPx}px ${FONT_SANS}`;
    ctx.fillText(jobText, rx + 26, barY + barH * 0.66);

    ctx.font = `800 ${Math.round(h * 0.036)}px ${FONT_MONO}`;
    const arrows = ">>>";
    ctx.fillText(arrows, rx + rw - 24 - ctx.measureText(arrows).width, barY + barH * 0.64);

    const gridY = barY + barH + Math.round(ih * 0.030);
    const cardGap = Math.round(rw * 0.035);
    const halfW = (rw - cardGap) / 2;
    const modH = Math.round(ih * 0.130);

    const drawHudModule = (mx, my, mw, mh, label, val, highlightAccent) => {
      ctx.fillStyle = p.panel;
      chamferRectPath(ctx, mx, my, mw, mh, 10, 0, 10, 0);
      ctx.fill();
      ctx.strokeStyle = p.border;
      ctx.lineWidth = 1.5;
      ctx.stroke();

      ctx.fillStyle = p.muted;
      ctx.font = `700 ${Math.round(h * 0.022)}px ${FONT_MONO}`;
      ctx.fillText(label, mx + 14, my + Math.round(mh * 0.34));

      const vPx = fitText(ctx, val, mw - 28, Math.round(h * 0.038), Math.round(h * 0.022), "800", FONT_SANS);
      ctx.fillStyle = highlightAccent ? p.accent : p.ink;
      ctx.font = `800 ${vPx}px ${FONT_SANS}`;
      ctx.fillText(val, mx + 14, my + Math.round(mh * 0.78));
    };

    drawHudModule(rx, gridY, halfW, modH, "DIVISION // 所属部门", state.department || "薪水小偷部", false);
    drawHudModule(rx + halfW + cardGap, gridY, halfW, modH, "CLEARANCE // 权限等级", "CLASS-S // VERIFIED", p.isDarkSurface);

    const mottoY = gridY + modH + Math.round(ih * 0.026);
    const mottoH = Math.round(ih * 0.114);
    ctx.fillStyle = p.panel;
    chamferRectPath(ctx, rx, mottoY, rw, mottoH, 0, 12, 0, 12);
    ctx.fill();
    ctx.strokeStyle = p.border;
    ctx.lineWidth = 1.5;
    ctx.stroke();

    ctx.fillStyle = p.accent;
    ctx.fillRect(rx, mottoY, 6, mottoH);

    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(h * 0.02)}px ${FONT_MONO}`;
    ctx.fillText("TERMINAL LOG // 个人签名", rx + 18, mottoY + Math.round(mottoH * 0.34));

    const mottoText = state.motto || "只要工位坐得稳，摸鱼也能出绩效";
    const mPx = fitText(ctx, mottoText, rw - 36, Math.round(h * 0.034), Math.round(h * 0.02), "700", FONT_SANS);
    ctx.fillStyle = p.ink;
    ctx.font = `700 ${mPx}px ${FONT_SANS}`;
    ctx.fillText(mottoText, rx + 18, mottoY + Math.round(mottoH * 0.78));

    const footH = Math.round(ih * 0.136);
    const footY = portY + portH - footH;
    const qrSize = footH;

    drawRealQR(ctx, rx + rw - qrSize, footY, qrSize, state.qrText);

    const barcodeH = Math.round(footH * 0.64);
    drawBarcode(ctx, rx, footY + 4, rw - qrSize - 24, barcodeH, state.staffId || "HKR-0404", p.barcode);
    ctx.fillStyle = p.muted;
    ctx.font = `700 ${Math.round(h * 0.02)}px ${FONT_MONO}`;
    ctx.fillText(`CODE128 // ${(state.staffId || "HKR-0404").toUpperCase()} · SCAN QR FOR LINK`, rx, footY + footH - 2);

    if (!isPrint) {
      ctx.strokeStyle = p.isDarkSurface ? hexToRgba(p.accent, 0.35) : p.border;
      ctx.lineWidth = 3;
      chamferRectPath(ctx, 1.5, 1.5, w - 3, h - 3, Math.round(h * 0.042));
      ctx.stroke();
    }

    ctx.restore();

    if (isPrint && showGuides) {
      drawBadgePrintGuides(ctx, w, h, bleed, holeY);
    }
  }

  // ==========================================================================
  // 4. 35μm PCB 铜厚浮雕遮罩渲染（仅绘制文字与装饰花纹，白=突起铺铜，黑=平面）
  // ==========================================================================
  function renderPassReliefMask(ctx, w, h, state) {
    ctx.save();
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, w, h);

    const scaleX = w / 590;
    const scaleY = h / 1180;
    ctx.scale(scaleX, scaleY);

    tracePassOuterPath(ctx);
    ctx.clip();

    const WHT = "#FFFFFF";

    // 左上 L 型结构块
    ctx.fillStyle = WHT;
    ctx.beginPath();
    ctx.moveTo(91, 0);
    ctx.lineTo(158, 0);
    ctx.lineTo(158, 31);
    ctx.lineTo(121, 31);
    ctx.lineTo(121, 64);
    ctx.lineTo(91, 64);
    ctx.closePath();
    ctx.fill();

    // 左侧巨型 90° 竖排压缩体大字
    const vertText = (state.brandVertical || "HIKARI  STUDIO").toUpperCase();
    ctx.save();
    ctx.translate(22, 84);
    ctx.rotate(Math.PI / 2);
    ctx.scale(0.84, 1);
    const vPx = fitText(ctx, vertText, 575 / 0.84, 72, 34, "800", FONT_COND);
    ctx.font = `800 ${vPx}px ${FONT_COND}`;
    ctx.fillStyle = WHT;
    ctx.fillText(vertText, 0, 0);
    ctx.restore();

    // 下半部地形等高线花纹（适度加粗至 2.2px，让实体 PCB 35μm 铜纹触感更明显）
    if (state.showContour) {
      ctx.save();
      ctx.beginPath();
      ctx.rect(99, 685, 491, 495);
      ctx.clip();
      drawContourOverlay(ctx, 99, 685, 491, 495, `${state.serial}-${state.charName}`, WHT, 2.2);
      ctx.restore();
    }

    // 右侧五折线箭头 + 侧轨文字 + 像素阶梯
    ctx.fillStyle = WHT;
    ctx.fillRect(519, 626, 30, 59);
    ctx.fillRect(482, 654, 37, 31);

    ctx.save();
    ctx.strokeStyle = WHT;
    ctx.lineWidth = 3.2;
    ctx.lineCap = "square";
    ctx.lineJoin = "miter";
    [172, 182, 192, 202, 248].forEach((cy) => {
      ctx.beginPath();
      ctx.moveTo(562 - 10, cy);
      ctx.lineTo(562, cy + 7);
      ctx.lineTo(562 + 10, cy);
      ctx.stroke();
    });
    ctx.restore();

    ctx.save();
    ctx.translate(557, 456);
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = WHT;
    ctx.font = `700 11.5px ${FONT_MONO}`;
    ctx.fillText("HIKARI STUDIO INC.", 0, 0);
    ctx.restore();

    // 左下竖排编号文字 + 霓虹带
    ctx.save();
    ctx.translate(73, 965);
    ctx.rotate(Math.PI / 2);
    ctx.fillStyle = WHT;
    ctx.font = `700 10.5px ${FONT_MONO}`;
    ctx.fillText(`HIKARI - ${(state.serial || "HKR-001").toUpperCase()}`, 0, 0);
    ctx.restore();
    ctx.fillStyle = WHT;
    ctx.fillRect(89, 685, 10, 495);

    // 中央大型职业/自定义徽章花纹 + 45° 细斜线
    drawWatermarkEmblem(
      ctx,
      state.emblem || "caster",
      355,
      955,
      112,
      WHT,
      WHT,
      state.emblemImg,
      false,
      1.0
    );
    ctx.save();
    ctx.strokeStyle = WHT;
    ctx.lineWidth = 2.4;
    ctx.beginPath();
    ctx.moveTo(116, 974);
    ctx.lineTo(253, 837);
    ctx.stroke();
    ctx.restore();

    // 右下全部文字、分隔线、装饰条与品牌印章
    const enMain = (state.codename || "HIKARI // UNIT").toUpperCase();
    ctx.save();
    ctx.translate(114, 748);
    ctx.scale(0.85, 1);
    const enPx = fitText(ctx, enMain, 444 / 0.85, 56, 26, "800", FONT_COND);
    ctx.font = `800 ${enPx}px ${FONT_COND}`;
    ctx.fillStyle = WHT;
    ctx.fillText(enMain, 0, 0);
    ctx.restore();

    ctx.fillStyle = WHT;
    ctx.fillRect(116, 761, 456, 2.0);
    ctx.font = `700 12.5px ${FONT_MONO}`;
    ctx.fillText(`HIKARI - ${(state.serial || "HKR-001").toUpperCase()}`, 116, 777);
    ctx.fillRect(116, 785, 456, 1.8);

    ctx.font = `700 15px ${FONT_MONO}`;
    ctx.fillText("OPERATOR", 116, 814);

    const rightTitle = state.charName || "哈基米";
    const rtPx = fitText(ctx, rightTitle, 326, 26, 15, "800", FONT_SANS);
    ctx.font = `800 ${rtPx}px ${FONT_SANS}`;
    const rtW = ctx.measureText(rightTitle).width;
    ctx.fillText(rightTitle, 570 - rtW, 816);

    ctx.fillRect(116, 1084, 241, 16);

    const line1Text = state.quote || "Ready to assist.";
    const l1Px = fitText(ctx, line1Text, 328, 15.5, 11, "600", FONT_SANS);
    ctx.font = `600 ${l1Px}px ${FONT_SANS}`;
    ctx.fillText(line1Text, 116, 1124);

    const line2Text = (state.division || "HIKARI STUDIO // PASS").toUpperCase();
    const l2Px = fitText(ctx, line2Text, 328, 13, 10, "700", FONT_SANS);
    ctx.font = `700 ${l2Px}px ${FONT_SANS}`;
    ctx.fillText(line2Text, 116, 1145);

    ctx.font = `700 12px ${FONT_MONO}`;
    ctx.fillText("@HIKARI_STUDIO", 116, 1165);

    drawBrandSeal(ctx, 458, 1112, WHT, state.emblemImg, false);
    ctx.restore();
  }

  function renderVerticalBadgeReliefMask(ctx, w, h, state) {
    ctx.save();
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, w, h);

    const WHT = "#FFFFFF";
    const iw = w, ih = h;
    const topH = Math.round(ih * 0.122);
    const row1H = Math.round(topH * 0.54);
    const padX = Math.round(iw * 0.062);

    if (state.showContour) {
      drawContourOverlay(ctx, 0, 0, w, topH, `HDR-${state.staffId}`, WHT, 2.2);
    }
    ctx.fillStyle = WHT;
    ctx.fillRect(0, topH - 4, w, 4);
    ctx.font = `800 ${Math.round(w * 0.030)}px ${FONT_MONO}`;
    ctx.fillText("HKR // TALOS", Math.round(iw * 0.032), Math.round(row1H * 0.66));

    const hazW = Math.round(iw * 0.16);
    drawHazardStripes(ctx, iw - hazW - Math.round(iw * 0.038), Math.round(row1H * 0.24), hazW, Math.round(row1H * 0.56), 6, WHT, "#000000");

    const compY = Math.round(topH * 0.82);
    const compText = state.company || "宇宙摸鱼研究院";
    const compPx = fitText(ctx, compText, iw * 0.66, Math.round(w * 0.036), Math.round(w * 0.024), "800", FONT_SANS);
    ctx.fillStyle = WHT;
    ctx.font = `800 ${compPx}px ${FONT_SANS}`;
    ctx.fillText(compText, padX, compY);
    ctx.font = `700 ${Math.round(w * 0.022)}px ${FONT_MONO}`;
    const secTag = "ID-CARD // CR80";
    ctx.fillText(secTag, iw - padX - ctx.measureText(secTag).width, compY - 2);

    const portW = Math.round(iw * 0.48);
    const portX = Math.round((iw - portW) / 2);
    const portY = topH + Math.round(ih * 0.022);
    const portH = Math.round(ih * 0.382);
    ctx.strokeStyle = WHT;
    ctx.lineWidth = 2.2;
    const leftRulerX = portX - 24;
    const rightRulerX = portX + portW + 24;
    ctx.beginPath();
    ctx.moveTo(leftRulerX, portY + 12); ctx.lineTo(leftRulerX, portY + portH - 12);
    ctx.moveTo(rightRulerX, portY + 12); ctx.lineTo(rightRulerX, portY + portH - 12);
    for (let ty = portY + 20, stepIdx = 0; ty <= portY + portH - 20; ty += 18, stepIdx++) {
      const tickLen = stepIdx % 4 === 0 ? 11 : 5;
      ctx.moveTo(leftRulerX - tickLen, ty); ctx.lineTo(leftRulerX, ty);
      ctx.moveTo(rightRulerX, ty); ctx.lineTo(rightRulerX + tickLen, ty);
    }
    ctx.stroke();
    drawTechCorners(ctx, portX - 6, portY - 6, portW + 12, portH + 12, 16, 4.0, WHT);

    const rx = padX, rw = iw - padX * 2;
    const idY = portY + portH + Math.round(ih * 0.022);
    const embSize = Math.round(iw * 0.112);
    drawEmblemImage(ctx, state.emblemImg, rx + rw - embSize / 2, idY + embSize / 2, embSize * 0.68, WHT, false, 1);

    const jobEnText = (state.jobEn || "CHIEF SLACKER ARCHITECT").toUpperCase();
    const jobEnPx = fitText(ctx, `// ${jobEnText}`, rw - embSize - 20, Math.round(w * 0.025), Math.round(w * 0.018), "700", FONT_MONO);
    ctx.fillStyle = WHT;
    ctx.font = `700 ${jobEnPx}px ${FONT_MONO}`;
    ctx.fillText(`// ${jobEnText}`, rx, idY + Math.round(ih * 0.017));

    const nameText = state.name || "哈基米";
    const namePx = fitText(ctx, nameText, rw - embSize - 24, Math.round(w * 0.084), Math.round(w * 0.048), "900", FONT_SANS);
    ctx.font = `900 ${namePx}px ${FONT_SANS}`;
    ctx.fillText(nameText, rx, idY + Math.round(ih * 0.065));

    const barY = idY + Math.round(ih * 0.084);
    const barH = Math.round(ih * 0.056);
    if (state.showContour) {
      ctx.save();
      chamferRectPath(ctx, rx, barY, rw, barH, 0, 16, 0, 16);
      ctx.clip();
      drawContourOverlay(ctx, rx, barY, rw, barH, `BAR-${state.staffId}-${state.jobTitle}`, WHT, 2.2);
      ctx.restore();
    }
    const jobText = state.jobTitle || "首席电子哈基米架构师";
    const jobPx = fitText(ctx, jobText, rw - 104, Math.round(w * 0.043), Math.round(w * 0.026), "900", FONT_SANS);
    ctx.fillStyle = WHT;
    ctx.font = `900 ${jobPx}px ${FONT_SANS}`;
    ctx.fillText(jobText, rx + 24, barY + barH * 0.64);
    ctx.font = `800 ${Math.round(w * 0.034)}px ${FONT_MONO}`;
    const arrows = ">>>";
    ctx.fillText(arrows, rx + rw - 20 - ctx.measureText(arrows).width, barY + barH * 0.63);

    const gridY = barY + barH + Math.round(ih * 0.015);
    const cardGap = Math.round(rw * 0.032);
    const halfW = (rw - cardGap) / 2;
    const modH = Math.round(ih * 0.082);
    const drawModText = (mx, my, mw, mh, label, val) => {
      ctx.fillStyle = WHT;
      ctx.font = `700 ${Math.round(w * 0.021)}px ${FONT_MONO}`;
      ctx.fillText(label, mx + 14, my + Math.round(mh * 0.34));
      const vPx = fitText(ctx, val, mw - 28, Math.round(w * 0.035), Math.round(w * 0.021), "800", FONT_SANS);
      ctx.font = `800 ${vPx}px ${FONT_SANS}`;
      ctx.fillText(val, mx + 14, my + Math.round(mh * 0.77));
    };
    drawModText(rx, gridY, halfW, modH, "DIVISION // 所属部门", state.department || "多模态整活部");
    drawModText(rx + halfW + cardGap, gridY, halfW, modH, "CLEARANCE // 权限等级", "CLASS-S // VERIFIED");

    const mottoY = gridY + modH + Math.round(ih * 0.014);
    const mottoH = Math.round(ih * 0.076);
    ctx.fillStyle = WHT;
    ctx.fillRect(rx, mottoY, 6, mottoH);
    ctx.font = `700 ${Math.round(w * 0.020)}px ${FONT_MONO}`;
    ctx.fillText("TERMINAL LOG // 个人签名", rx + 18, mottoY + Math.round(mottoH * 0.34));
    const mottoText = state.motto || "只要跑得够快，Bug 就追不上我";
    const mPx = fitText(ctx, mottoText, rw - 36, Math.round(w * 0.032), Math.round(w * 0.020), "700", FONT_SANS);
    ctx.font = `700 ${mPx}px ${FONT_SANS}`;
    ctx.fillText(mottoText, rx + 18, mottoY + Math.round(mottoH * 0.77));

    ctx.restore();
  }

  function renderHorizontalBadgeReliefMask(ctx, w, h, state) {
    ctx.save();
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, w, h);

    const WHT = "#FFFFFF";
    const iw = w, ih = h;
    const topH = Math.round(ih * 0.145);
    const padX = Math.round(iw * 0.038);

    if (state.showContour) {
      drawContourOverlay(ctx, 0, 0, w, topH, `HDR-${state.staffId}`, WHT, 2.2);
    }
    ctx.fillStyle = WHT;
    ctx.font = `800 ${Math.round(h * 0.036)}px ${FONT_MONO}`;
    ctx.fillText("HKR // TALOS", Math.round(iw * 0.025), Math.round(topH * 0.62));

    const hazW = Math.round(iw * 0.095);
    drawHazardStripes(ctx, iw - hazW - Math.round(iw * 0.025), Math.round(topH * 0.22), hazW, Math.round(topH * 0.56), 7, WHT, "#000000");

    const compRightEdge = iw - hazW - Math.round(iw * 0.045);
    const compText = state.company || "宇宙摸鱼研究院";
    const compPx = fitText(ctx, compText, Math.max(120, iw * 0.35), Math.round(h * 0.042), Math.round(h * 0.022), "800", FONT_SANS);
    ctx.fillStyle = WHT;
    ctx.font = `800 ${compPx}px ${FONT_SANS}`;
    ctx.fillText(compText, compRightEdge - ctx.measureText(compText).width, Math.round(topH * 0.64));

    const bodyY = topH + Math.round(ih * 0.055);
    const bodyH = ih - topH - Math.round(ih * 0.11);
    const portW = Math.round(iw * 0.315);
    const portX = padX, portY = bodyY, portH = bodyH;
    drawTechCorners(ctx, portX - 6, portY - 6, portW + 12, portH + 12, 18, 4.0, WHT);

    const rx = portX + portW + Math.round(iw * 0.042);
    const rw = iw - padX - rx;
    const embSize = Math.round(h * 0.115);
    drawEmblemImage(ctx, state.emblemImg, rx + rw - embSize / 2, portY + embSize / 2, embSize * 0.68, WHT, false, 1);

    const jobEnText = (state.jobEn || "CHIEF SLACKER ARCHITECT").toUpperCase();
    ctx.fillStyle = WHT;
    ctx.font = `700 ${Math.round(h * 0.026)}px ${FONT_MONO}`;
    ctx.fillText(`// ${jobEnText}`, rx, portY + Math.round(h * 0.028));

    const nameText = state.name || "哈基米";
    const namePx = fitText(ctx, nameText, rw - embSize - 24, Math.round(h * 0.105), Math.round(h * 0.052), "900", FONT_SANS);
    ctx.font = `900 ${namePx}px ${FONT_SANS}`;
    ctx.fillText(nameText, rx, portY + Math.round(h * 0.125));

    const barY = portY + Math.round(h * 0.165);
    const barH = Math.round(h * 0.115);
    if (state.showContour) {
      ctx.save();
      chamferRectPath(ctx, rx, barY, rw, barH, 0, 18, 0, 18);
      ctx.clip();
      drawContourOverlay(ctx, rx, barY, rw, barH, `BAR-${state.staffId}-${state.jobTitle}`, WHT, 2.2);
      ctx.restore();
    }
    const jobText = state.jobTitle || "首席带薪摸鱼架构师";
    const jobPx = fitText(ctx, jobText, rw - 110, Math.round(h * 0.052), Math.round(h * 0.028), "900", FONT_SANS);
    ctx.fillStyle = WHT;
    ctx.font = `900 ${jobPx}px ${FONT_SANS}`;
    ctx.fillText(jobText, rx + 26, barY + barH * 0.66);
    ctx.font = `800 ${Math.round(h * 0.036)}px ${FONT_MONO}`;
    const arrows = ">>>";
    ctx.fillText(arrows, rx + rw - 24 - ctx.measureText(arrows).width, barY + barH * 0.64);

    const gridY = barY + barH + Math.round(ih * 0.030);
    const cardGap = Math.round(rw * 0.035);
    const halfW = (rw - cardGap) / 2;
    const modH = Math.round(ih * 0.130);
    const drawModText = (mx, my, mw, mh, label, val) => {
      ctx.fillStyle = WHT;
      ctx.font = `700 ${Math.round(h * 0.022)}px ${FONT_MONO}`;
      ctx.fillText(label, mx + 14, my + Math.round(mh * 0.34));
      const vPx = fitText(ctx, val, mw - 28, Math.round(h * 0.038), Math.round(h * 0.022), "800", FONT_SANS);
      ctx.font = `800 ${vPx}px ${FONT_SANS}`;
      ctx.fillText(val, mx + 14, my + Math.round(mh * 0.78));
    };
    drawModText(rx, gridY, halfW, modH, "DIVISION // 所属部门", state.department || "薪水小偷部");
    drawModText(rx + halfW + cardGap, gridY, halfW, modH, "CLEARANCE // 权限等级", "CLASS-S // VERIFIED");

    const mottoY = gridY + modH + Math.round(ih * 0.026);
    const mottoH = Math.round(ih * 0.114);
    ctx.fillStyle = WHT;
    ctx.fillRect(rx, mottoY, 6, mottoH);
    ctx.font = `700 ${Math.round(h * 0.02)}px ${FONT_MONO}`;
    ctx.fillText("TERMINAL LOG // 个人签名", rx + 18, mottoY + Math.round(mottoH * 0.34));
    const mottoText = state.motto || "只要工位坐得稳，摸鱼也能出绩效";
    const mPx = fitText(ctx, mottoText, rw - 36, Math.round(h * 0.034), Math.round(h * 0.02), "700", FONT_SANS);
    ctx.font = `700 ${mPx}px ${FONT_SANS}`;
    ctx.fillText(mottoText, rx + 18, mottoY + Math.round(mottoH * 0.78));

    ctx.restore();
  }

  function renderReliefMask(ctx, w, h, mode, state) {
    if (mode === "pass") {
      renderPassReliefMask(ctx, w, h, state);
    } else if (state.orientation === "vertical") {
      renderVerticalBadgeReliefMask(ctx, w, h, state);
    } else {
      renderHorizontalBadgeReliefMask(ctx, w, h, state);
    }
  }

  function renderWorkBadge(ctx, w, h, state, img, options) {
    if (state.orientation === "vertical") {
      renderEndfieldVerticalCard(ctx, w, h, state, img, options);
      return;
    }
    renderEndfieldHorizontalCard(ctx, w, h, state, img, options);
  }

  return {
    renderArknightsPass,
    renderWorkBadge,
    renderReliefMask
  };
})();
