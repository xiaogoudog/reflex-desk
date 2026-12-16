import { execFileSync } from "node:child_process";
import { existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, resolve } from "node:path";

const here = dirname(fileURLToPath(import.meta.url));
const CLI_PATH = resolve(here, "../build/reflex_core_cli" + (process.platform === "win32" ? ".exe" : ""));

export function hasNativeCore() {
  return existsSync(CLI_PATH);
}

function runNative(args, input = undefined) {
  return execFileSync(CLI_PATH, args, {
    input,
    encoding: "utf8",
    maxBuffer: 32 * 1024 * 1024,
  }).trim();
}

export function nativeSha256(text) {
  return runNative(["sha256"], text);
}

export function nativePlain(html) {
  return runNative(["plain"], html);
}

export function nativeLookupCik(symbol) {
  try {
    return runNative(["cik", symbol]);
  } catch {
    return null;
  }
}

export function nativeParseFredCsv(csv, seriesId, endDate, op = "raw") {
  const raw = runNative(["fred", seriesId, endDate, op], csv);
  return JSON.parse(raw);
}

export function nativeParseTreasuryCsv(csv, endDate) {
  return JSON.parse(runNative(["treasury-csv", endDate], csv));
}

export function nativeParseTreasuryXml(xml, endDate) {
  return JSON.parse(runNative(["treasury-xml", endDate], xml));
}

export function nativeParseOccCsv(csv, symbol, dayIso) {
  return JSON.parse(runNative(["occ", symbol, dayIso], csv));
}

export function nativeEvaluateRisk(risk, endPrice) {
  const args = [
    "payoff",
    risk.type,
    String(risk.equity),
    String(risk.stockBudget),
    String(risk.spot),
    String(risk.shares),
    String(risk.contracts),
    String(risk.callK),
    String(risk.callPremium),
    String(risk.putK),
    String(risk.putPremium),
    String(endPrice),
  ];
  if (risk.type === "bullCall" || risk.type === "bearPut") {
    args.push(String(risk.shortK), String(risk.shortPremium));
  }
  return JSON.parse(runNative(args));
}

export function nativeParseAwsHtml(html) {
  return JSON.parse(runNative(["aws"], html));
}

export function nativeParseCloudHtml(html, symbol) {
  return JSON.parse(runNative(["cloud", symbol], html));
}
