// ============================================================================
// 明日方舟通行证生成器 (HKR Studio) - 交互控制、职业/自定义徽标与双格式导出逻辑
// ============================================================================

(function () {
  const { EMBLEM_TYPES, CHARACTER_PRESETS, PASS_THEMES, BADGE_THEMES, FUNNY_JOBS } = window.HKR_PRESETS;
  const { renderArknightsPass, renderWorkBadge, renderReliefMask } = window.HKR_RENDERER;

  const firstChar = CHARACTER_PRESETS[0];

  function createInitialState() {
    return {
      mode: "pass", // "pass" | "badge"
      charId: firstChar.id,
      imageSrc: firstChar.path,
      portrait: { scale: 1.0, offsetX: 0, offsetY: 0 },
      showHole: true,
      showContour: true,
      showPrintGuides: false,
      exportScale: 2,
      emblem: firstChar.passDefaults.emblem,
      emblemGroup: "endfield",
      customEmblemSrc: null,
      emblemTint: true,
      pass: {
        themeId: firstChar.passDefaults.themeId || PASS_THEMES[0].id,
        custom: { accent: null, sheen: null, dark: null },
        brandVertical: firstChar.passDefaults.brandVertical || "HIKARI  STUDIO",
        charName: firstChar.passDefaults.charName,
        codename: firstChar.passDefaults.codename,
        division: firstChar.passDefaults.division,
        serial: firstChar.passDefaults.serial,
        quote: firstChar.passDefaults.quote,
        qrText: firstChar.passDefaults.qrText || "https://c1ement314.github.io/arknights-pass-generator/",
        showPassQr: false
      },
      badge: {
        themeId: firstChar.badgeDefaults.themeId || BADGE_THEMES[0].id,
        custom: { accent: null, dark: null, bg: null },
        orientation: "vertical", // "vertical" (CR80竖版工牌) | "horizontal" (CR80横版终末地)
        name: firstChar.badgeDefaults.name,
        company: firstChar.badgeDefaults.company,
        jobTitle: firstChar.badgeDefaults.jobTitle,
        jobEn: firstChar.badgeDefaults.jobEn,
        department: firstChar.badgeDefaults.department,
        staffId: firstChar.badgeDefaults.staffId,
        motto: firstChar.badgeDefaults.motto,
        qrText: firstChar.badgeDefaults.qrText || "https://c1ement314.github.io/arknights-pass-generator/"
      }
    };
  }

  let state = createInitialState();
  let activeImage = null;
  let customEmblemImg = null;
  let funnyIndex = 0;
  let toastTimer = null;

  const emblemImageCache = {};

  const canvas = document.getElementById("previewCanvas");
  const ctx = canvas.getContext("2d");

  const el = {
    tabPass: document.getElementById("tabPass"),
    tabBadge: document.getElementById("tabBadge"),
    passPanel: document.getElementById("passPanel"),
    badgePanel: document.getElementById("badgePanel"),
    passVisualGroup: document.getElementById("passVisualGroup"),
    badgeVisualGroup: document.getElementById("badgeVisualGroup"),
    charGrid: document.getElementById("charGrid"),
    imageUpload: document.getElementById("imageUpload"),
    uploadBtn: document.getElementById("uploadBtn"),
    resetPortraitBtn: document.getElementById("resetPortraitBtn"),
    scaleSlider: document.getElementById("scaleSlider"),
    offsetXSlider: document.getElementById("offsetXSlider"),
    offsetYSlider: document.getElementById("offsetYSlider"),
    scaleVal: document.getElementById("scaleVal"),
    offsetXVal: document.getElementById("offsetXVal"),
    offsetYVal: document.getElementById("offsetYVal"),

    passCharName: document.getElementById("passCharName"),
    passSerial: document.getElementById("passSerial"),
    passCodename: document.getElementById("passCodename"),
    passDivision: document.getElementById("passDivision"),
    passBrandVertical: document.getElementById("passBrandVertical"),
    passQuote: document.getElementById("passQuote"),
    passQrText: document.getElementById("passQrText"),
    showPassQrChk: document.getElementById("showPassQrChk"),
    passSwatches: document.getElementById("passSwatches"),
    passCustomAccent: document.getElementById("passCustomAccent"),
    passCustomSheen: document.getElementById("passCustomSheen"),
    passCustomDark: document.getElementById("passCustomDark"),
    resetPassColorsBtn: document.getElementById("resetPassColorsBtn"),

    randomFunnyBtn: document.getElementById("randomFunnyBtn"),
    orientVerticalBtn: document.getElementById("orientVerticalBtn"),
    orientHorizontalBtn: document.getElementById("orientHorizontalBtn"),
    badgeName: document.getElementById("badgeName"),
    badgeStaffId: document.getElementById("badgeStaffId"),
    badgeCompany: document.getElementById("badgeCompany"),
    badgeJobTitle: document.getElementById("badgeJobTitle"),
    badgeJobEn: document.getElementById("badgeJobEn"),
    badgeDepartment: document.getElementById("badgeDepartment"),
    badgeMotto: document.getElementById("badgeMotto"),
    badgeQrText: document.getElementById("badgeQrText"),
    badgeSwatches: document.getElementById("badgeSwatches"),
    badgeCustomAccent: document.getElementById("badgeCustomAccent"),
    badgeCustomDark: document.getElementById("badgeCustomDark"),
    badgeCustomBg: document.getElementById("badgeCustomBg"),
    resetBadgeColorsBtn: document.getElementById("resetBadgeColorsBtn"),

    emblemRow: document.getElementById("emblemRow"),
    emblemGroupTabs: document.getElementById("emblemGroupTabs"),
    emblemUpload: document.getElementById("emblemUpload"),
    uploadEmblemBtn: document.getElementById("uploadEmblemBtn"),
    emblemTintChk: document.getElementById("emblemTintChk"),
    clearEmblemBtn: document.getElementById("clearEmblemBtn"),
    showHoleChk: document.getElementById("showHoleChk"),
    showContourChk: document.getElementById("showContourChk"),
    showPrintGuidesChk: document.getElementById("showPrintGuidesChk"),
    exportScaleTabs: document.getElementById("exportScaleTabs"),
    dimBadge: document.getElementById("dimBadge"),
    resetAllBtn: document.getElementById("resetAllBtn"),
    exportDigitalBtn: document.getElementById("exportDigitalBtn"),
    exportPrintBtn: document.getElementById("exportPrintBtn"),
    pcblgBridgeBar: document.getElementById("pcblgBridgeBar"),
    pcblgSpecHint: document.getElementById("pcblgSpecHint"),
    pcblgSideTabs: document.getElementById("pcblgSideTabs"),
    pcblgSilkTabs: document.getElementById("pcblgSilkTabs"),
    pcblgSyncShapeChk: document.getElementById("pcblgSyncShapeChk"),
    pcblgEmbossChk: document.getElementById("pcblgEmbossChk"),
    pcblgImportBtn: document.getElementById("pcblgImportBtn"),
    toast: document.getElementById("toast")
  };

  let pcblgTargetSide = 2; // 2 = 双面导入（默认）, 0 = 仅正面, 1 = 仅背面
  let pcblgColorSilk = true; // true = 彩色丝印（彩印，默认）, false = 普通丝印

  function showToast(msg) {
    if (!el.toast) return;
    el.toast.textContent = msg;
    el.toast.classList.remove("hidden");
    if (toastTimer) clearTimeout(toastTimer);
    toastTimer = setTimeout(() => {
      el.toast.classList.add("hidden");
    }, 2600);
  }

  function getTheme(list, id) {
    return list.find((t) => t.id === id) || list[0];
  }

  function loadAndDraw(src) {
    const img = new Image();
    img.onload = () => {
      activeImage = img;
      redraw();
    };
    img.src = src;
  }

  function preloadEmblems() {
    EMBLEM_TYPES.forEach((em) => {
      const img = new Image();
      img.onload = () => {
        emblemImageCache[em.id] = img;
        if (state.emblem === em.id && !state.customEmblemSrc) {
          redraw();
        }
      };
      img.src = em.path;
    });
  }

  function hasTransparentPixels(img) {
    try {
      const probe = document.createElement("canvas");
      const size = 48;
      probe.width = size;
      probe.height = size;
      const pctx = probe.getContext("2d");
      pctx.drawImage(img, 0, 0, size, size);
      const data = pctx.getImageData(0, 0, size, size).data;
      for (let i = 3; i < data.length; i += 4) {
        if (data[i] < 245) return true;
      }
      return false;
    } catch (_) {
      return true;
    }
  }

  function getActiveEmblemImg() {
    if (state.customEmblemSrc && customEmblemImg) return customEmblemImg;
    return emblemImageCache[state.emblem] || null;
  }

  function getCanvasSize(isPrint) {
    if (state.mode === "pass") {
      return isPrint ? { w: 638, h: 1228 } : { w: 750, h: 1500 };
    }
    if (state.badge.orientation === "vertical") {
      return isPrint ? { w: 685, h: 1058 } : { w: 900, h: 1426 };
    }
    return isPrint ? { w: 1058, h: 685 } : { w: 1426, h: 900 };
  }

  function renderToCanvas(targetCtx, w, h, options) {
    const emblemImg = getActiveEmblemImg();
    const emblemKeepOriginal = Boolean(state.customEmblemSrc && !state.emblemTint);

    if (state.mode === "pass") {
      const theme = getTheme(PASS_THEMES, state.pass.themeId);
      renderArknightsPass(
        targetCtx,
        w,
        h,
        {
          ...state.pass,
          emblem: state.emblem,
          emblemImg,
          emblemKeepOriginal,
          theme,
          portrait: state.portrait,
          showHole: state.showHole,
          showContour: state.showContour
        },
        activeImage,
        options
      );
    } else {
      const theme = getTheme(BADGE_THEMES, state.badge.themeId);
      renderWorkBadge(
        targetCtx,
        w,
        h,
        {
          ...state.badge,
          emblem: state.emblem,
          emblemImg,
          emblemKeepOriginal,
          theme,
          portrait: state.portrait,
          showHole: state.showHole,
          showContour: state.showContour
        },
        activeImage,
        options
      );
    }
  }

  function renderExportScaleTabs() {
    const mult = state.exportScale || 2;
    if (el.exportScaleTabs) {
      el.exportScaleTabs.querySelectorAll(".seg-tab").forEach((tab) => {
        tab.classList.toggle("active", Number(tab.dataset.scale) === mult);
      });
    }
    if (el.exportPrintBtn) {
      el.exportPrintBtn.textContent = `导出 ${mult * 300}DPI 印刷版 PNG`;
    }
  }

  function redraw() {
    const { w, h } = getCanvasSize(false);
    if (canvas.width !== w || canvas.height !== h) {
      canvas.width = w;
      canvas.height = h;
    }
    const mult = state.exportScale || 2;
    el.dimBadge.textContent = `${Math.round(w * mult)} x ${Math.round(h * mult)} px`;
    renderToCanvas(ctx, w, h, { isPrint: false, showGuides: false });
  }

  function syncColorPickers() {
    const passTheme = getTheme(PASS_THEMES, state.pass.themeId);
    el.passCustomAccent.value = state.pass.custom.accent || passTheme.accent;
    el.passCustomSheen.value = state.pass.custom.sheen || passTheme.sheen || passTheme.gradEnd;
    el.passCustomDark.value = state.pass.custom.dark || passTheme.dark;

    const badgeTheme = getTheme(BADGE_THEMES, state.badge.themeId);
    el.badgeCustomAccent.value = state.badge.custom.accent || badgeTheme.accent;
    el.badgeCustomDark.value = state.badge.custom.dark || badgeTheme.dark;
    el.badgeCustomBg.value = state.badge.custom.bg || badgeTheme.bg;
  }

  function renderCharButtons() {
    el.charGrid.innerHTML = "";
    CHARACTER_PRESETS.forEach((preset) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "char-btn" + (state.charId === preset.id ? " active" : "");
      btn.innerHTML = `<img src="${preset.path}" alt="${preset.label}" /><span>${preset.label}</span>`;
      btn.addEventListener("click", () => {
        state.charId = preset.id;
        state.imageSrc = preset.path;
        state.portrait = { scale: 1.0, offsetX: 0, offsetY: 0 };
        state.emblem = preset.passDefaults.emblem || "ef_caster";
        const foundEmblem = EMBLEM_TYPES.find((item) => item.id === state.emblem);
        if (foundEmblem) state.emblemGroup = foundEmblem.group;
        syncSliders();

        Object.assign(state.pass, preset.passDefaults);
        state.pass.custom = { accent: null, sheen: null, dark: null };
        Object.assign(state.badge, preset.badgeDefaults);
        state.badge.custom = { accent: null, dark: null, bg: null };

        syncInputs();
        syncColorPickers();
        renderCharButtons();
        renderEmblemGroupTabs();
        renderEmblems();
        renderSwatches();
        loadAndDraw(preset.path);
      });
      el.charGrid.appendChild(btn);
    });
    randomizeContourButtons(el.charGrid);
  }

  function renderEmblemGroupTabs() {
    if (!el.emblemGroupTabs) return;
    el.emblemGroupTabs.querySelectorAll(".seg-tab").forEach((tab) => {
      tab.classList.toggle("active", tab.dataset.group === state.emblemGroup);
    });
  }

  function renderEmblems() {
    el.emblemRow.innerHTML = "";
    el.emblemRow.classList.toggle("cols-3", state.emblemGroup === "endfield");
    el.emblemRow.classList.toggle("cols-4", state.emblemGroup !== "endfield");

    const list = EMBLEM_TYPES.filter((em) => em.group === state.emblemGroup);
    list.forEach((em) => {
      const btn = document.createElement("button");
      btn.type = "button";
      const isSelected = !state.customEmblemSrc && state.emblem === em.id;
      btn.className = "emblem-btn" + (isSelected ? " active" : "");
      btn.innerHTML = `<span class="emblem-thumb"><img src="${em.path}" alt="${em.name}" /></span><span>${em.name}</span>`;
      btn.addEventListener("click", () => {
        state.emblem = em.id;
        state.customEmblemSrc = null;
        customEmblemImg = null;
        state.emblemTint = true;
        if (el.emblemTintChk) el.emblemTintChk.checked = true;
        if (el.clearEmblemBtn) el.clearEmblemBtn.classList.add("hidden");
        renderEmblems();
        redraw();
      });
      el.emblemRow.appendChild(btn);
    });
    randomizeContourButtons(el.emblemRow);
  }

  function randomizeContourButtons(scopeRoot) {
    const root = scopeRoot || document;
    const selector = ".btn-primary, .btn-dark, .mode-tab, .char-btn, .orient-btn, .swatch-btn, .emblem-btn";
    root.querySelectorAll(selector).forEach((node) => {
      if (node.dataset.topoInit) return;
      node.dataset.topoInit = "1";
      node.style.setProperty("--topo-x", `${Math.floor(Math.random() * 90)}%`);
      node.style.setProperty("--topo-y", `${Math.floor(Math.random() * 90)}%`);
      node.style.setProperty("--topo-size", `${175 + Math.floor(Math.random() * 115)}px`);
    });
  }

  function hasCustom(obj) {
    return Boolean(obj.accent || obj.sheen || obj.dark || obj.bg);
  }

  function renderSwatches() {
    const passCustomized = hasCustom(state.pass.custom);
    el.passSwatches.innerHTML = "";
    PASS_THEMES.forEach((t) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "swatch-btn" + (!passCustomized && state.pass.themeId === t.id ? " active" : "");
      btn.innerHTML = `<span class="swatch-dot" style="background:linear-gradient(135deg,${t.gradStart},${t.gradEnd})"></span>${t.name}`;
      btn.addEventListener("click", () => {
        state.pass.themeId = t.id;
        state.pass.custom = { accent: null, sheen: null, dark: null };
        syncColorPickers();
        renderSwatches();
        redraw();
      });
      el.passSwatches.appendChild(btn);
    });

    const badgeCustomized = hasCustom(state.badge.custom);
    el.badgeSwatches.innerHTML = "";
    BADGE_THEMES.forEach((t) => {
      const btn = document.createElement("button");
      btn.type = "button";
      btn.className = "swatch-btn" + (!badgeCustomized && state.badge.themeId === t.id ? " active" : "");
      btn.innerHTML = `<span class="swatch-dot" style="background:linear-gradient(135deg,${t.dark} 50%,${t.accent} 50%)"></span>${t.name}`;
      btn.addEventListener("click", () => {
        state.badge.themeId = t.id;
        state.badge.custom = { accent: null, dark: null, bg: null };
        syncColorPickers();
        renderSwatches();
        redraw();
      });
      el.badgeSwatches.appendChild(btn);
    });
    randomizeContourButtons(el.badgeSwatches);
    randomizeContourButtons(el.passSwatches);
  }

  function syncSliders() {
    el.scaleSlider.value = state.portrait.scale;
    el.offsetXSlider.value = state.portrait.offsetX;
    el.offsetYSlider.value = state.portrait.offsetY;
    el.scaleVal.textContent = Number(state.portrait.scale).toFixed(2);
    el.offsetXVal.textContent = String(Math.round(state.portrait.offsetX));
    el.offsetYVal.textContent = String(Math.round(state.portrait.offsetY));
  }

  function syncInputs() {
    el.passCharName.value = state.pass.charName;
    el.passSerial.value = state.pass.serial;
    el.passCodename.value = state.pass.codename;
    el.passDivision.value = state.pass.division;
    el.passBrandVertical.value = state.pass.brandVertical || "";
    el.passQuote.value = state.pass.quote;
    if (el.passQrText) el.passQrText.value = state.pass.qrText || "";
    if (el.showPassQrChk) el.showPassQrChk.checked = Boolean(state.pass.showPassQr);

    el.badgeName.value = state.badge.name;
    el.badgeStaffId.value = state.badge.staffId;
    el.badgeCompany.value = state.badge.company;
    el.badgeJobTitle.value = state.badge.jobTitle;
    el.badgeJobEn.value = state.badge.jobEn;
    el.badgeDepartment.value = state.badge.department;
    el.badgeMotto.value = state.badge.motto;
    if (el.badgeQrText) el.badgeQrText.value = state.badge.qrText || "";
    if (el.showHoleChk) el.showHoleChk.checked = Boolean(state.showHole);
    if (el.showContourChk) el.showContourChk.checked = Boolean(state.showContour);
    if (el.showPrintGuidesChk) el.showPrintGuidesChk.checked = Boolean(state.showPrintGuides);
    if (el.emblemTintChk) el.emblemTintChk.checked = Boolean(state.emblemTint);
    if (el.clearEmblemBtn) el.clearEmblemBtn.classList.toggle("hidden", !state.customEmblemSrc);

    el.orientVerticalBtn.classList.toggle("active", state.badge.orientation === "vertical");
    el.orientHorizontalBtn.classList.toggle("active", state.badge.orientation === "horizontal");
    renderExportScaleTabs();
  }

  function switchMode(newMode) {
    state.mode = newMode;
    el.tabPass.classList.toggle("active", newMode === "pass");
    el.tabBadge.classList.toggle("active", newMode === "badge");
    el.passPanel.classList.toggle("hidden", newMode !== "pass");
    el.badgePanel.classList.toggle("hidden", newMode !== "badge");
    el.passVisualGroup.classList.toggle("hidden", newMode !== "pass");
    el.badgeVisualGroup.classList.toggle("hidden", newMode !== "badge");
    syncColorPickers();
    redraw();
  }

  function exportPng(isPrint) {
    const { w, h } = getCanvasSize(isPrint);
    const mult = state.exportScale || 2;
    const outW = Math.round(w * mult);
    const outH = Math.round(h * mult);
    const offscreen = document.createElement("canvas");
    offscreen.width = outW;
    offscreen.height = outH;
    const offCtx = offscreen.getContext("2d");
    offCtx.imageSmoothingEnabled = true;
    offCtx.imageSmoothingQuality = "high";
    offCtx.scale(mult, mult);
    renderToCanvas(offCtx, w, h, { isPrint, showGuides: isPrint && state.showPrintGuides });

    const dataUrl = offscreen.toDataURL("image/png");
    const link = document.createElement("a");
    const prefix = state.mode === "pass" ? `HKR_Studio_pass_${state.pass.charName}` : `HKR_Studio_badge_${state.badge.name}`;
    const dpi = mult * 300;
    const suffix = isPrint ? `${dpi}dpi_print_bleed` : `digital_${mult}x`;
    link.download = `${prefix}_${suffix}.png`;
    link.href = dataUrl;
    link.click();
    showToast(isPrint ? `已导出 ${dpi}DPI 印刷出血版 (${outW}x${outH})` : `已导出高清电子版 PNG (${outW}x${outH})`);
  }

  el.tabPass.addEventListener("click", () => switchMode("pass"));
  el.tabBadge.addEventListener("click", () => switchMode("badge"));

  el.uploadBtn.addEventListener("click", () => el.imageUpload.click());
  el.imageUpload.addEventListener("change", (evt) => {
    const file = evt.target.files && evt.target.files[0];
    if (!file) return;
    const reader = new FileReader();
    reader.onload = (e) => {
      state.charId = "custom";
      state.imageSrc = e.target.result;
      state.portrait = { scale: 1.0, offsetX: 0, offsetY: 0 };
      syncSliders();
      renderCharButtons();
      loadAndDraw(e.target.result);
    };
    reader.readAsDataURL(file);
  });

  if (el.emblemGroupTabs) {
    el.emblemGroupTabs.addEventListener("click", (evt) => {
      const btn = evt.target.closest(".seg-tab");
      if (!btn || !btn.dataset.group) return;
      state.emblemGroup = btn.dataset.group;
      renderEmblemGroupTabs();
      renderEmblems();
    });
  }

  if (el.uploadEmblemBtn && el.emblemUpload) {
    el.uploadEmblemBtn.addEventListener("click", () => el.emblemUpload.click());
    el.emblemUpload.addEventListener("change", (evt) => {
      const file = evt.target.files && evt.target.files[0];
      if (!file) return;
      const reader = new FileReader();
      reader.onload = (e) => {
        const img = new Image();
        img.onload = () => {
          customEmblemImg = img;
          state.customEmblemSrc = e.target.result;
          const transparent = hasTransparentPixels(img);
          state.emblemTint = transparent;
          if (el.emblemTintChk) el.emblemTintChk.checked = transparent;
          if (el.clearEmblemBtn) el.clearEmblemBtn.classList.remove("hidden");
          renderEmblems();
          redraw();
          showToast(transparent ? "已加载自定义透明徽标" : "检测到无透明底，已自动切换为保持原色");
        };
        img.src = e.target.result;
      };
      reader.readAsDataURL(file);
      evt.target.value = "";
    });
  }

  if (el.emblemTintChk) {
    el.emblemTintChk.addEventListener("change", () => {
      state.emblemTint = el.emblemTintChk.checked;
      redraw();
    });
  }

  if (el.clearEmblemBtn) {
    el.clearEmblemBtn.addEventListener("click", () => {
      state.customEmblemSrc = null;
      customEmblemImg = null;
      state.emblemTint = true;
      if (el.emblemTintChk) el.emblemTintChk.checked = true;
      el.clearEmblemBtn.classList.add("hidden");
      renderEmblems();
      redraw();
      showToast("已恢复明日方舟职业徽标");
    });
  }

  el.resetPortraitBtn.addEventListener("click", () => {
    state.portrait = { scale: 1.0, offsetX: 0, offsetY: 0 };
    syncSliders();
    redraw();
  });

  if (el.resetAllBtn) {
    el.resetAllBtn.addEventListener("click", () => {
      const currentMode = state.mode;
      state = createInitialState();
      state.mode = currentMode;
      customEmblemImg = null;
      syncSliders();
      syncInputs();
      syncColorPickers();
      renderCharButtons();
      renderEmblemGroupTabs();
      renderEmblems();
      renderSwatches();
      loadAndDraw(state.imageSrc);
      showToast("已重置为庄方宜初始默认参数");
    });
  }

  [el.scaleSlider, el.offsetXSlider, el.offsetYSlider].forEach((slider) => {
    slider.addEventListener("input", () => {
      state.portrait.scale = parseFloat(el.scaleSlider.value);
      state.portrait.offsetX = parseFloat(el.offsetXSlider.value);
      state.portrait.offsetY = parseFloat(el.offsetYSlider.value);
      syncSliders();
      redraw();
    });
  });

  let dragging = false;
  let lastX = 0;
  let lastY = 0;
  canvas.addEventListener("pointerdown", (e) => {
    dragging = true;
    lastX = e.clientX;
    lastY = e.clientY;
    canvas.setPointerCapture(e.pointerId);
  });
  canvas.addEventListener("pointermove", (e) => {
    if (!dragging) return;
    const dx = e.clientX - lastX;
    const dy = e.clientY - lastY;
    lastX = e.clientX;
    lastY = e.clientY;
    state.portrait.offsetX = Math.max(-50, Math.min(50, state.portrait.offsetX + dx * 0.22));
    state.portrait.offsetY = Math.max(-50, Math.min(50, state.portrait.offsetY + dy * 0.22));
    syncSliders();
    redraw();
  });
  canvas.addEventListener("pointerup", () => {
    dragging = false;
  });

  el.passCharName.addEventListener("input", () => { state.pass.charName = el.passCharName.value; redraw(); });
  el.passSerial.addEventListener("input", () => { state.pass.serial = el.passSerial.value; redraw(); });
  el.passCodename.addEventListener("input", () => { state.pass.codename = el.passCodename.value; redraw(); });
  el.passDivision.addEventListener("input", () => { state.pass.division = el.passDivision.value; redraw(); });
  el.passBrandVertical.addEventListener("input", () => { state.pass.brandVertical = el.passBrandVertical.value; redraw(); });
  el.passQuote.addEventListener("input", () => { state.pass.quote = el.passQuote.value; redraw(); });
  if (el.passQrText) {
    el.passQrText.addEventListener("input", () => { state.pass.qrText = el.passQrText.value; redraw(); });
  }
  if (el.showPassQrChk) {
    el.showPassQrChk.addEventListener("change", () => { state.pass.showPassQr = el.showPassQrChk.checked; redraw(); });
  }

  el.badgeName.addEventListener("input", () => { state.badge.name = el.badgeName.value; redraw(); });
  el.badgeStaffId.addEventListener("input", () => { state.badge.staffId = el.badgeStaffId.value; redraw(); });
  el.badgeCompany.addEventListener("input", () => { state.badge.company = el.badgeCompany.value; redraw(); });
  el.badgeJobTitle.addEventListener("input", () => { state.badge.jobTitle = el.badgeJobTitle.value; redraw(); });
  el.badgeJobEn.addEventListener("input", () => { state.badge.jobEn = el.badgeJobEn.value; redraw(); });
  el.badgeDepartment.addEventListener("input", () => { state.badge.department = el.badgeDepartment.value; redraw(); });
  el.badgeMotto.addEventListener("input", () => { state.badge.motto = el.badgeMotto.value; redraw(); });
  if (el.badgeQrText) {
    el.badgeQrText.addEventListener("input", () => { state.badge.qrText = el.badgeQrText.value; redraw(); });
  }

  el.orientVerticalBtn.addEventListener("click", () => {
    state.badge.orientation = "vertical";
    el.orientVerticalBtn.classList.add("active");
    el.orientHorizontalBtn.classList.remove("active");
    redraw();
  });
  el.orientHorizontalBtn.addEventListener("click", () => {
    state.badge.orientation = "horizontal";
    el.orientHorizontalBtn.classList.add("active");
    el.orientVerticalBtn.classList.remove("active");
    redraw();
  });

  el.randomFunnyBtn.addEventListener("click", () => {
    funnyIndex = (funnyIndex + 1 + Math.floor(Math.random() * 3)) % FUNNY_JOBS.length;
    const item = FUNNY_JOBS[funnyIndex];
    state.badge.company = item.company;
    state.badge.jobTitle = item.jobTitle;
    state.badge.jobEn = item.jobEn;
    state.badge.department = item.department;
    state.badge.motto = item.motto;
    syncInputs();
    redraw();
  });

  el.passCustomAccent.addEventListener("input", () => {
    state.pass.custom.accent = el.passCustomAccent.value;
    renderSwatches();
    redraw();
  });
  el.passCustomSheen.addEventListener("input", () => {
    state.pass.custom.sheen = el.passCustomSheen.value;
    renderSwatches();
    redraw();
  });
  el.passCustomDark.addEventListener("input", () => {
    state.pass.custom.dark = el.passCustomDark.value;
    renderSwatches();
    redraw();
  });
  el.resetPassColorsBtn.addEventListener("click", () => {
    state.pass.custom = { accent: null, sheen: null, dark: null };
    syncColorPickers();
    renderSwatches();
    redraw();
  });

  el.badgeCustomAccent.addEventListener("input", () => {
    state.badge.custom.accent = el.badgeCustomAccent.value;
    renderSwatches();
    redraw();
  });
  el.badgeCustomDark.addEventListener("input", () => {
    state.badge.custom.dark = el.badgeCustomDark.value;
    renderSwatches();
    redraw();
  });
  el.badgeCustomBg.addEventListener("input", () => {
    state.badge.custom.bg = el.badgeCustomBg.value;
    renderSwatches();
    redraw();
  });
  el.resetBadgeColorsBtn.addEventListener("click", () => {
    state.badge.custom = { accent: null, dark: null, bg: null };
    syncColorPickers();
    renderSwatches();
    redraw();
  });

  el.showHoleChk.addEventListener("change", () => {
    state.showHole = el.showHoleChk.checked;
    redraw();
  });
  if (el.showContourChk) {
    el.showContourChk.addEventListener("change", () => {
      state.showContour = el.showContourChk.checked;
      redraw();
    });
  }
  el.showPrintGuidesChk.addEventListener("change", () => {
    state.showPrintGuides = el.showPrintGuidesChk.checked;
  });
  if (el.exportScaleTabs) {
    el.exportScaleTabs.addEventListener("click", (evt) => {
      const btn = evt.target.closest(".seg-tab");
      if (!btn || !btn.dataset.scale) return;
      state.exportScale = Number(btn.dataset.scale) || 2;
      renderExportScaleTabs();
      redraw();
    });
  }

  el.exportDigitalBtn.addEventListener("click", () => exportPng(false));
  el.exportPrintBtn.addEventListener("click", () => exportPng(true));

  // ---- PCB_lightgraph 本地回环深度联动 ----
  function rectPoly(x, y, w, h) {
    return [
      [x, y],
      [x + w, y],
      [x + w, y + h],
      [x, y + h]
    ];
  }

  function getPcbBoardMeta() {
    if (state.mode === "pass") {
      // 官方通行认证 590 x 1180 刀版外轮廓（归一化到 [0..1] x [0..1]）
      const W = 590;
      const H = 1180;
      const pt = (x, y) => [x / W, y / H];
      const r = (x, y, w, h) => rectPoly(x / W, y / H, w / W, h / H);

      const outline = [
        pt(0, 0), pt(590, 0), pt(590, 96), pt(574, 112), pt(574, 691),
        pt(590, 707), pt(590, 1165), pt(575, 1180), pt(0, 1180)
      ];

      // 按渲染层级从上到下排列，C++ 侧依次占用像素实现无重叠精准图层分区
      const regions = [];
      if (state.pass.showPassQr) {
        regions.push({ name: "二维码区", polygons: [r(480, 1006, 90, 90)] });
      }
      regions.push(
        { name: "右上金蓝角标", polygons: [[pt(549, 0), pt(590, 0), pt(590, 66), pt(549, 107)]] },
        {
          name: "右侧工业侧轨",
          polygons: [
            [pt(549, 107), pt(590, 66), pt(590, 739), pt(549, 698)],
            r(519, 626, 30, 59),
            r(482, 654, 37, 31)
          ]
        },
        {
          name: "左上结构块",
          polygons: [[pt(91, 0), pt(158, 0), pt(158, 31), pt(121, 31), pt(121, 64), pt(91, 64)]]
        },
        { name: "左侧竖排大字", polygons: [r(0, 64, 96, 621)] },
        { name: "左下条形码与霓虹带", polygons: [r(0, 685, 99, 495)] },
        { name: "右下文字与编号区", polygons: [r(108, 694, 470, 134), r(108, 1076, 470, 98)] },
        { name: "下半部底板与徽章", polygons: [r(99, 685, 491, 495)] },
        { name: "上半区立绘主图", polygons: [r(0, 0, 556, 686)] }
      );

      return {
        cardType: "pass",
        orientation: "vertical",
        title: state.pass.charName || "arknights_pass",
        widthMm: 50.0,
        heightMm: 100.0,
        cornerRadiusPct: 0,
        customOutlineNorm: outline,
        holeEnabled: Boolean(state.showHole),
        holeShape: 1, // BoardShapeConfig::Slot
        holePreset: 8, // BoardShapeConfig::Custom
        holePosXPct: 50,
        holePosYPct: 4,
        holeDiameterPct: 6,
        holeSlotLengthPct: 45,
        regions,
        specText: state.showHole
          ? `50 × 100 mm · 通行证异形刀版 + 挂绳槽 + ${regions.length} 个图层区域`
          : `50 × 100 mm · 通行证异形刀版 + ${regions.length} 个图层区域`
      };
    }

    if (state.badge.orientation === "vertical") {
      // CR80 竖版工牌：54.0 × 85.6 mm（对应 renderer.js 归一化比例）
      const regions = [
        { name: "顶部标题栏", polygons: [rectPoly(0, 0, 1, 0.122)] },
        { name: "证件照立绘仓", polygons: [rectPoly(0.260, 0.144, 0.480, 0.382)] },
        { name: "职业徽标区", polygons: [rectPoly(0.826, 0.548, 0.112, 0.071)] },
        { name: "姓名与职务横幅", polygons: [rectPoly(0.062, 0.548, 0.876, 0.140)] },
        { name: "部门与签名卡片", polygons: [rectPoly(0.062, 0.703, 0.876, 0.172)] },
        { name: "底部二维码", polygons: [rectPoly(0.811, 0.896, 0.127, 0.080)] },
        { name: "底部条形码", polygons: [rectPoly(0.062, 0.896, 0.735, 0.080)] }
      ];
      return {
        cardType: "badge",
        orientation: "vertical",
        title: state.badge.name || "cr80_badge_v",
        widthMm: 54.0,
        heightMm: 85.6,
        cornerRadiusPct: 6,
        customOutlineNorm: [],
        holeEnabled: Boolean(state.showHole),
        holeShape: 1,
        holePreset: 8,
        holePosXPct: 50,
        holePosYPct: 4,
        holeDiameterPct: 4,
        holeSlotLengthPct: 18,
        regions,
        specText: state.showHole
          ? `54 × 85.6 mm (CR80 竖版) · 挂绳槽 + ${regions.length} 个图层区域`
          : `54 × 85.6 mm (CR80 竖版) · ${regions.length} 个图层区域`
      };
    }

    // CR80 横版工牌：85.6 × 54.0 mm
    const regions = [
      { name: "顶部遥测横条", polygons: [rectPoly(0, 0, 1, 0.145)] },
      { name: "左侧立绘仓", polygons: [rectPoly(0.038, 0.200, 0.315, 0.745)] },
      { name: "职业徽标区", polygons: [rectPoly(0.889, 0.200, 0.073, 0.115)] },
      { name: "姓名与职务横幅", polygons: [rectPoly(0.395, 0.200, 0.567, 0.280)] },
      { name: "部门与签名卡片", polygons: [rectPoly(0.395, 0.510, 0.567, 0.270)] },
      { name: "底部二维码", polygons: [rectPoly(0.876, 0.809, 0.086, 0.136)] },
      { name: "底部条形码", polygons: [rectPoly(0.395, 0.809, 0.468, 0.136)] }
    ];
    return {
      cardType: "badge",
      orientation: "horizontal",
      title: state.badge.name || "cr80_badge_h",
      widthMm: 85.6,
      heightMm: 54.0,
      cornerRadiusPct: 6,
      customOutlineNorm: [],
      holeEnabled: Boolean(state.showHole),
      holeShape: 1,
      holePreset: 8,
      holePosXPct: 50,
      holePosYPct: 6,
      holeDiameterPct: 4,
      holeSlotLengthPct: 14,
      regions,
      specText: state.showHole
        ? `85.6 × 54 mm (CR80 横版) · 挂绳槽 + ${regions.length} 个图层区域`
        : `85.6 × 54 mm (CR80 横版) · ${regions.length} 个图层区域`
    };
  }

  function updatePcbSpecHint() {
    if (!el.pcblgSpecHint) return;
    el.pcblgSpecHint.textContent = getPcbBoardMeta().specText;
  }

  async function importToPcbLightgraph() {
    if (!el.pcblgImportBtn) return;
    const syncBoardShape = el.pcblgSyncShapeChk ? el.pcblgSyncShapeChk.checked : true;
    const meta = getPcbBoardMeta();
    const { w, h } = getCanvasSize(false);
    const mult = state.exportScale || 2;
    const outW = Math.round(w * mult);
    const outH = Math.round(h * mult);

    const offscreen = document.createElement("canvas");
    offscreen.width = outW;
    offscreen.height = outH;
    const offCtx = offscreen.getContext("2d");
    offCtx.imageSmoothingEnabled = true;
    offCtx.imageSmoothingQuality = "high";
    offCtx.scale(mult, mult);

    // 同步板框和挂绳孔时，先隐藏纯视觉透明挂孔，让 PCB_lightgraph 生成真实物理铣槽
    const prevShowHole = state.showHole;
    if (syncBoardShape && state.showHole) {
      state.showHole = false;
    }
    try {
      renderToCanvas(offCtx, w, h, { isPrint: false, showGuides: false });
    } finally {
      state.showHole = prevShowHole;
    }

    const imageBase64 = offscreen.toDataURL("image/png");

    // 默认生成像素级「文字与花纹 35μm 铜厚突起」遮罩
    const embossTextAndPattern = el.pcblgEmbossChk ? el.pcblgEmbossChk.checked : true;
    let reliefMaskBase64 = "";
    if (embossTextAndPattern && typeof renderReliefMask === "function") {
      const maskCanvas = document.createElement("canvas");
      maskCanvas.width = outW;
      maskCanvas.height = outH;
      const maskCtx = maskCanvas.getContext("2d");
      maskCtx.imageSmoothingEnabled = false;
      maskCtx.scale(mult, mult);
      const activeModeState = state.mode === "pass"
        ? {
            ...state.pass,
            emblem: state.emblem,
            emblemImg: getActiveEmblemImg(),
            showContour: state.showContour
          }
        : {
            ...state.badge,
            emblem: state.emblem,
            emblemImg: getActiveEmblemImg(),
            showContour: state.showContour
          };
      renderReliefMask(maskCtx, w, h, state.mode, activeModeState);
      reliefMaskBase64 = maskCanvas.toDataURL("image/png");
    }

    const prevLabel = el.pcblgImportBtn.textContent;
    el.pcblgImportBtn.disabled = true;
    el.pcblgImportBtn.textContent = "正在导入...";

    try {
      const resp = await fetch("/api/import", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({
          imageBase64,
          reliefMaskBase64,
          embossTextAndPattern,
          targetSide: pcblgTargetSide,
          isColorSilk: pcblgColorSilk,
          syncBoardShape,
          ...meta
        })
      });
      const json = await resp.json().catch(() => ({}));
      if (!resp.ok || !json.ok) {
        showToast("导入失败：" + (json.error || ("HTTP " + resp.status)));
      } else {
        const sideLabel = pcblgTargetSide === 2 ? "双面" : (pcblgTargetSide === 1 ? "背面" : "正面");
        const silkLabel = pcblgColorSilk ? "彩印" : "普通丝印";
        const reliefLabel = embossTextAndPattern ? " · 文字花纹突起" : "";
        showToast(`已导入 ${sideLabel} · ${silkLabel}${reliefLabel} (${meta.widthMm}×${meta.heightMm}mm)`);
      }
    } catch (err) {
      showToast("连接 PCB_lightgraph 失败：" + (err && err.message ? err.message : "网络错误"));
    } finally {
      el.pcblgImportBtn.disabled = false;
      el.pcblgImportBtn.textContent = prevLabel;
    }
  }

  function initPcbBridge() {
    if (!el.pcblgBridgeBar) return;
    fetch("/api/info")
      .then((r) => (r.ok ? r.json() : null))
      .then((info) => {
        if (!info || info.host !== "PCB_lightgraph") return;
        el.pcblgBridgeBar.classList.remove("hidden");
        updatePcbSpecHint();
      })
      .catch(() => {});

    if (el.pcblgSideTabs) {
      el.pcblgSideTabs.addEventListener("click", (evt) => {
        const btn = evt.target.closest(".seg-tab");
        if (!btn || btn.dataset.side === undefined) return;
        const parsed = Number(btn.dataset.side);
        pcblgTargetSide = (parsed === 0 || parsed === 1 || parsed === 2) ? parsed : 2;
        el.pcblgSideTabs.querySelectorAll(".seg-tab").forEach((t) => {
          t.classList.toggle("active", Number(t.dataset.side) === pcblgTargetSide);
        });
      });
    }
    if (el.pcblgSilkTabs) {
      el.pcblgSilkTabs.addEventListener("click", (evt) => {
        const btn = evt.target.closest(".seg-tab");
        if (!btn || !btn.dataset.silk) return;
        pcblgColorSilk = btn.dataset.silk === "color";
        el.pcblgSilkTabs.querySelectorAll(".seg-tab").forEach((t) => {
          t.classList.toggle("active", (t.dataset.silk === "color") === pcblgColorSilk);
        });
      });
    }
    if (el.pcblgImportBtn) {
      el.pcblgImportBtn.addEventListener("click", importToPcbLightgraph);
    }
    // 切换模式、方向、二维码或挂绳孔时实时刷新板框与区域规格提示
    [el.tabPass, el.tabBadge, el.orientVerticalBtn, el.orientHorizontalBtn, el.showHoleChk, el.showPassQrChk].forEach((node) => {
      if (!node) return;
      node.addEventListener("click", () => setTimeout(updatePcbSpecHint, 0));
      node.addEventListener("change", () => setTimeout(updatePcbSpecHint, 0));
    });
  }

  initPcbBridge();

  preloadEmblems();
  renderCharButtons();
  renderEmblemGroupTabs();
  renderEmblems();
  renderSwatches();
  randomizeContourButtons();
  syncSliders();
  syncInputs();
  syncColorPickers();
  loadAndDraw(state.imageSrc);
})();
