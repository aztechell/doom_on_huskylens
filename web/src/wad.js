function setLanguage(language) {
  const lang = language === "ru" ? "ru" : "en";
  document.documentElement.lang = lang;
  for (const button of document.querySelectorAll("[data-language]")) {
    button.setAttribute("aria-pressed", String(button.dataset.language === lang));
  }
  for (const link of document.querySelectorAll('a.brand, a.back')) {
    link.href = "./?lang=" + lang;
  }
  history.replaceState(null, "", "?lang=" + lang);
}

for (const button of document.querySelectorAll("[data-language]")) {
  button.addEventListener("click", () => setLanguage(button.dataset.language));
}
setLanguage(new URLSearchParams(location.search).get("lang") || navigator.language.split("-")[0]);
