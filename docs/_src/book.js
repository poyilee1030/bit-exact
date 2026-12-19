// bit-exact 教學書：全書共用的小段 JS。沒有 JS 時頁面照樣能讀，只是少了複製按鈕。
document.addEventListener("DOMContentLoaded", () => {
  // 每個「貼上執行」的指令塊加一個複製按鈕。
  for (const block of document.querySelectorAll(".cmd")) {
    const label = block.querySelector(".cmd-label");
    const code = block.querySelector("code");
    if (!label || !code || !navigator.clipboard) continue;
    const btn = document.createElement("button");
    btn.className = "copy";
    btn.type = "button";
    btn.textContent = "複製";
    btn.addEventListener("click", () => {
      navigator.clipboard.writeText(code.textContent).then(() => {
        btn.textContent = "已複製";
        setTimeout(() => (btn.textContent = "複製"), 1200);
      });
    });
    label.appendChild(btn);
  }
});
