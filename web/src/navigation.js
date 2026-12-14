const toggle = document.querySelector("#menu-toggle");
const menu = document.querySelector("#sections");

function expand(open) {
  toggle.setAttribute("aria-expanded", String(open));
  menu.classList.toggle("expanded", open);
}

toggle.addEventListener("click", () => expand(!menu.classList.contains("expanded")));
document.addEventListener("keydown", event => {
  if (event.key === "Escape" && menu.classList.contains("expanded")) {
    expand(false);
    toggle.focus();
  }
});

export function localizeMenu(lang) {
  for (const link of menu.querySelectorAll("a[data-page]")) {
    const url = new URL(link.href);
    url.searchParams.set("lang", lang);
    link.href = "./" + url.pathname.split("/").pop() + url.search;
  }
  const brand = document.querySelector(".brand");
  if (!brand.hash) brand.href = "./?lang=" + lang;
  history.replaceState(null, "", "?lang=" + lang + location.hash);
}

export function protectFlash(active) {
  for (const link of document.querySelectorAll("header a, footer a")) {
    if (link.hash === "#installer") continue;
    if (active) link.target = "_blank";
    else link.removeAttribute("target");
  }
}
