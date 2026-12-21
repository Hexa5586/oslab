// 离线页直接从磁盘打开。查找只用本页内嵌的文件和符号表。
(() => {
  "use strict";

  document.documentElement.classList.add("js");
  document.querySelectorAll(".enhanced[hidden]").forEach(item => { item.hidden = false; });

  const box = document.querySelector("#lookup");
  if (box) {
    const notice = document.querySelector("#notice");
    const help = notice.textContent;
    const clear = document.querySelector("#clear");
    const rows = Array.from(document.querySelectorAll(".chapters li"), row => ({
      row,
      text: row.textContent.toLowerCase(),
      labName: row.querySelector("h3").textContent.split("　")[0],
      files: JSON.parse(row.dataset.index),
      matches: row.querySelector(".matches"),
    }));

    function filter() {
      const query = box.value.normalize("NFKC").trim().toLowerCase();
      // 按实验号筛选整行，避免把实验十一或函数名里的数字也算到实验一。
      const number = query.match(/^(?:实验|lab)?\s*(\d+)$/);
      const byName = /^实验[零一二三四五六七八九十]+$/.test(query);
      let count = 0;
      for (const { row, labName, text, files, matches } of rows) {
        matches.replaceChildren();
        if (number || byName) {
          row.hidden = number ? row.dataset.lab !== number[1] : labName !== query;
          if (!row.hidden) count++;
          continue;
        }
        if (query) {
          const hits = [];
          for (const [file, symbols] of Object.entries(files)) {
            if (file.toLowerCase().includes(query)) hits.push([file, "", 0]);
            for (const [name, line] of Object.entries(symbols)) {
              if (name.toLowerCase().includes(query)) hits.push([file, name, line]);
            }
          }
          // 完整名称排在片段命中前面。较宽泛的查询只在导读中列出头几个。
          const exact = ([file, name]) => (name || file).toLowerCase() === query;
          hits.sort((a, b) => Number(exact(b)) - Number(exact(a)));
          for (const [file, name, line] of hits.slice(0, 4)) {
            const a = document.createElement("a");
            a.textContent = line ? name + " · " + file + " " + line : file;
            a.href = row.dataset.path + file + ".html" + (line ? "#L" + line : "");
            matches.append(a);
          }
          if (hits.length > 4) {
            const more = document.createElement("span");
            more.textContent = "另有 " + (hits.length - 4) + " 处";
            matches.append(more);
          }
        }
        row.hidden = !text.includes(query) && !matches.childElementCount;
        if (!row.hidden) count++;
      }
      clear.hidden = !query;
      notice.textContent = !query ? help : count
        ? "找到 " + count + " 个版本。点击文件名或符号名查看源码。"
        : "没有找到。可以试试实验四、lab3-s、trap.S 或 oslab_main。";
    }

    function reset() {
      box.value = "";
      filter();
      box.focus();
    }
    box.addEventListener("input", filter);
    clear.addEventListener("click", reset);
    box.addEventListener("keydown", event => {
      if (event.key === "Escape") reset();
    });
    window.addEventListener("pageshow", filter);
  }

  const listing = document.querySelector("#listing");
  if (!listing) return;

  const wrap = document.querySelector("#wrap");
  // 窄屏初次打开时就能读全函数签名。读者仍可关掉换行来对齐多行代码。
  if (window.matchMedia("(max-width: 39rem)").matches) {
    listing.classList.add("wrap");
    wrap.setAttribute("aria-pressed", "true");
  }
  wrap.addEventListener("click", () => {
    const enabled = listing.classList.toggle("wrap");
    wrap.setAttribute("aria-pressed", String(enabled));
  });

  const mode = document.querySelector("#mode");
  if (mode) {
    function showChanges(enabled) {
      listing.classList.toggle("diff", enabled);
      mode.setAttribute("aria-pressed", String(enabled));
      mode.textContent = enabled ? "看完整文件" : "只看改动";
    }
    function revealHash() {
      const id = location.hash.slice(1);
      const target = document.getElementById(id);
      if (id === "diff" || id.startsWith("old")) showChanges(true);
      else if (!id || target?.classList.contains("far")) showChanges(false);
      if (target?.classList.contains("line")) target.scrollIntoView({ block: "center" });
    }
    mode.addEventListener("click", () => {
      // 优先保留眼前的第一个改动，避免在长文件中切换视图后回到第一行。
      const top = document.querySelector(".controls").getBoundingClientRect().bottom;
      const visible = Array.from(listing.querySelectorAll(".line:not(.del):not(.far)"));
      const next = visible.find(line => line.getBoundingClientRect().bottom > top);
      const anchor = next || visible.at(-1);
      const oldY = anchor?.getBoundingClientRect().top;
      showChanges(!listing.classList.contains("diff"));
      if (anchor && oldY <= innerHeight) window.scrollBy(0, anchor.getBoundingClientRect().top - oldY);
      else if (anchor) anchor.scrollIntoView({ block: "center" });
    });
    window.addEventListener("hashchange", revealHash);
    revealHash();
  }
})();
