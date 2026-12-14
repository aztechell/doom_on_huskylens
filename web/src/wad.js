import { localizeMenu } from "./navigation.js";
function setLanguage(language) {
  const lang = language === "ru" ? "ru" : "en";
  document.documentElement.lang = lang;
  for (const button of document.querySelectorAll("[data-language]")) {
    button.setAttribute("aria-pressed", String(button.dataset.language === lang));
  }
  localizeMenu(lang);
  document.title = document.querySelector('h1[lang="' + lang + '"]').textContent + " · DOOM on HuskyLens";

}

for (const button of document.querySelectorAll("[data-language]")) {
  button.addEventListener("click", () => setLanguage(button.dataset.language));
}
setLanguage(new URLSearchParams(location.search).get("lang") || navigator.language.split("-")[0]);
