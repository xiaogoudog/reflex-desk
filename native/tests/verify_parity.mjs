import assert from "node:assert/strict";
import { createHash } from "node:crypto";
import { plain } from "../../server/sources.mjs";
import { baseRisk, payoff, riskStats } from "../../public/model.mjs";
import {
  hasNativeCore,
  nativeSha256,
  nativePlain,
  nativeLookupCik,
  nativeParseFredCsv,
  nativeParseTreasuryCsv,
  nativeParseOccCsv,
  nativeEvaluateRisk,
  nativeParseAwsHtml,
  nativeParseCloudHtml,
} from "../../server/native-bridge.mjs";

assert.equal(hasNativeCore(), true, "Compiled native/build/reflex_core_cli must exist");

// 1. SHA-256 parity
const samplePayload = JSON.stringify([["cpi-yoy@2026-01-01", "3.0"], ["cpi-yoy@2026-02-01", "2.8"]]);
const jsHash = createHash("sha256").update(samplePayload).digest("hex");
const cHash = nativeSha256(samplePayload);
assert.equal(cHash, jsHash, "SHA-256 mismatch between C and JS");

// 2. HTML plain() parity
const sampleHtml = "<div>&nbsp;Amazon &amp; <b>AWS</b> &mdash; &#x32;&#48;26 &quot;Q3&quot;</div>";
assert.equal(nativePlain(sampleHtml), plain(sampleHtml), "HTML plain() mismatch");

// 3. Risk & payoff parity across all 4 strategies
for (const type of ["stock", "call", "put", "collar"]) {
  const r = { ...baseRisk, type };
  for (const endPrice of [150, 185, 200, 210, 260]) {
    const jsPf = payoff(r, endPrice);
    const jsSt = riskStats(r);
    const cRes = nativeEvaluateRisk(r, endPrice);
    assert.ok(!cRes.error, `Unexpected C risk error for ${type}: ${cRes.error}`);
    assert.ok(Math.abs(cRes.payoff.stock - jsPf.stock) < 1e-4);
    assert.ok(Math.abs(cRes.payoff.options - jsPf.options) < 1e-4);
    assert.ok(Math.abs(cRes.payoff.total - jsPf.total) < 1e-4);
    assert.ok(Math.abs(cRes.payoff.share - jsPf.share) < 1e-4);
    assert.ok(Math.abs(cRes.stats.invested - jsSt.invested) < 1e-4);
    assert.ok(Math.abs(cRes.stats.premium - jsSt.premium) < 1e-4);
    assert.ok(Math.abs(cRes.stats.cash - jsSt.cash) < 1e-4);
    assert.ok(Math.abs(cRes.stats.maxLoss - jsSt.maxLoss) < 1e-4);
    assert.equal(cRes.stats.equityOver, jsSt.equityOver);
    assert.equal(cRes.stats.optionsOver, jsSt.optionsOver);
  }
}

// 4. FRED CSV + YoY parity
const fredCsv = "DATE,CPIAUCNS\n2025-01-01,310.0\n2026-01-01,319.3\n";
const yoy = nativeParseFredCsv(fredCsv, "CPIAUCNS", "2026-11-26", "yoy");
assert.equal(yoy.length, 1);
assert.equal(yoy[0].date, "2026-01-01");
assert.ok(Math.abs(yoy[0].value - 3.0) < 1e-4);

// 5. Treasury CSV parity
const ustCsv = "\"Date\",\"2 Yr\",\"10 Yr\"\n11/24/2026,4.63,4.91\n";
const curve = nativeParseTreasuryCsv(ustCsv, "2026-11-26");
assert.equal(curve.length, 1);
assert.equal(curve[0].spread, 28);

// 6. OCC CSV parity
const occCsv = "quantity,underlying,symbol,actype,porc,exchange,actdate\n200,AMZN,AMZN,C,C,CBOE,11/24/2026\n100,AMZN,AMZN,M,P,CBOE,11/24/2026\n";
const occ = nativeParseOccCsv(occCsv, "AMZN", "2026-11-24");
assert.equal(occ.valid, true);
assert.equal(occ.call, 100);
assert.equal(occ.put, 50);

// 7. CIK, AWS, Cloud HTML
assert.equal(nativeLookupCik("AMZN"), "0001018724");
const aws = nativeParseAwsHtml("<table><tr><td>Q2 2026</td><td>Q3 2026</td></tr><tr><td>AWS Segment:</td></tr><tr><td>Net sales</td><td>$42,232</td><td>$45,984</td></tr><tr><td>Operating income</td><td>$16,621</td><td>$17,773</td></tr></table>");
assert.equal(aws.length, 2);
assert.equal(aws[1].date, "2026-Q3");

const gcp = nativeParseCloudHtml("<table><tr><th>Three Months Ended September 30,</th></tr><tr><th>Seg</th><th>2025</th><th>2026</th></tr><tr><td>Revenues:</td></tr><tr><td>Google Cloud</td><td>$11,353</td><td>$15,200</td></tr></table>", "GOOGL");
assert.equal(gcp.found, true);
assert.equal(gcp.sales.length, 2);

console.log("[PASS] C11 vs JS cross-language parity verification passed (100% match)!");
