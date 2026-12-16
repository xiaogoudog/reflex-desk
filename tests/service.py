"""Exercise the real HTTP daemon, scheduler, source parsers and disk database with deterministic upstreams."""
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import socket
import sqlite3
import subprocess
import tempfile
import time
from datetime import date, datetime, timedelta, timezone
from email.utils import format_datetime
from urllib.error import HTTPError
from urllib.request import build_opener, ProxyHandler, Request
from zoneinfo import ZoneInfo

ROOT = Path(__file__).resolve().parents[1]
TODAY = datetime.now(ZoneInfo("America/New_York")).date()
AGENCIES = {"AMZN": "0001018724", "GOOGL": "0001652044", "MSFT": "0000789019",
            "NVDA": "0001045810", "AMD": "0000002488", "AAPL": "0000320193", "META": "0001326801"}
TREASURY = "https://home.treasury.gov/resource-center/data-chart-center/interest-rates/"
FED = "https://www.federalreserve.gov/"
AMAZON = "https://ir.aboutamazon.com/"
SEC = "https://www.sec.gov/"
ACC = "0000123456-24-000001"
PAST = TODAY - timedelta(days=40)
PERIOD = PAST.isoformat()
UTC_EVENT = (datetime.now(timezone.utc) - timedelta(days=1)).replace(microsecond=0)
http = build_opener(ProxyHandler({}))

def fred_url(code, years):
    return f"https://fred.stlouisfed.org/graph/fredgraph.csv?id={code}&cosd={TODAY.year-years}-01-01"

def file_at(folder, url):
    return folder / hashlib.sha256(url.encode()).hexdigest()

def put(folder, url, data):
    file_at(folder, url).write_text(data if isinstance(data, str) else json.dumps(data))

def fixtures(folder):
    rows = re.findall(r'\{"([^"]+)",\s*"([^"]+)"', (ROOT / "backend/series_definitions.inc").read_text())
    assert len(rows) == 46
    for group, code in rows:
        values = [f"{year}-{month:02}-01,{100 + (year-TODAY.year+2)*12 + month}" for year in (TODAY.year-2, TODAY.year-1) for month in range(1, 13)]
        put(folder, fred_url(code, 4 if group == "growth" else 3), "DATE," + code + "\n" + "\n".join(values))
    curve_url = TREASURY + f"daily-treasury-rates.csv/{TODAY.year}/all?type=daily_treasury_yield_curve&field_tdr_date_value={TODAY.year}&page&_format=csv"
    put(folder, curve_url, '"Date","2 Yr","10 Yr"\n' + TODAY.strftime("%m/%d/%Y") + ",4.10,4.30\n")
    def rss(title, url):
        return f"<rss><channel><item><title>{title}</title><link>{url}</link><pubDate>{format_datetime(UTC_EVENT)}</pubDate></item></channel></rss>"
    put(folder, FED + "feeds/press_monetary.xml", rss("Federal Reserve issues FOMC statement", FED + "statement.htm"))
    put(folder, FED + "statement.htm", "<p>the target range for the federal funds rate at 4-1/4 to 4-1/2 percent</p>")
    put(folder, AMAZON + "rss/pressrelease.aspx?LanguageId=1", rss("Amazon Announces Third Quarter Results", AMAZON + "q3.htm"))
    put(folder, AMAZON + "q3.htm", "<table><tr><td>Q2 2026</td><td>Q3 2026</td></tr><tr><td>AWS Segment:</td></tr><tr><td>Net sales</td><td>$42,232</td><td>$45,984</td></tr><tr><td>Operating income</td><td>$16,621</td><td>$17,773</td></tr></table>")
    put(folder, SEC + "files/company_tickers.json", {"0": {"ticker": "TEST", "cik_str": 1234}})
    for symbol, cik in AGENCIES.items():
        recent = {"form": ["8-K"], "filingDate": [PERIOD], "reportDate": [PERIOD], "items": ["2.02"],
                  "accessionNumber": [ACC], "acceptanceDateTime": [UTC_EVENT.isoformat().replace("+00:00","Z")], "primaryDocument": ["report.htm"]}
        put(folder, f"https://data.sec.gov/submissions/CIK{cik}.json", {"name": symbol, "filings": {"recent": recent}})
        fact = {"start": "2024-01-01", "end": "2024-03-31", "filed": PERIOD, "form": "10-Q", "accn": ACC, "val": 300_000_000}
        facts = {tag: {"units": {"USD": [{**fact, "val": value}]}} for tag, value in
                 [("Revenues",300_000_000),("OperatingIncomeLoss",90_000_000),("NetCashProvidedByUsedInOperatingActivities",120_000_000),("PaymentsToAcquirePropertyPlantAndEquipment",30_000_000)]}
        facts["EarningsPerShareDiluted"] = {"units": {"USD/shares": [{**fact,"val":2.5}]}}
        put(folder, f"https://data.sec.gov/api/xbrl/companyfacts/CIK{cik}.json", {"entityName": symbol, "facts": {"us-gaap": facts}})
        secpath=f"{SEC}Archives/edgar/data/{int(cik)}/{ACC.replace('-','')}/"
        put(folder, secpath+ACC+"-index.htm", '<table><tr><td><a href="ex99.htm">Earnings</a></td><td>EX-99.1</td></tr></table>')
        cloud="Azure" if symbol=="MSFT" else "Google Cloud"
        # EDGAR can wrap even a four-digit year in several hundred bytes of styled markup.
        span = '<span style="' + 'color:black;' * 35 + '">' if symbol == "MSFT" else "<span>"
        def cell(value):
            return f"<td>{span}{value}</span></td>"
        heading = "Three\u00a0Months Ended" if symbol == "MSFT" else "Three Months Ended"
        put(folder, secpath+"ex99.htm", f"<table><tr><th>{heading} September 30,</th></tr>"
            f"<tr>{cell('Seg')}{cell('2025')}{cell('2026')}</tr><tr>{cell('Revenues:')}</tr>"
            f"<tr>{cell(cloud)}{cell('$11,353')}{cell('$15,200')}</tr></table>")
        # Cover both the launch-day report and older weekdays the seed is still catching up on.
        old = date(2026,11,23)
        for day in sorted({TODAY-timedelta(days=n) for n in range(12)} | {old+timedelta(days=n) for n in range(13)}):
            url = f"https://marketdata.theocc.com/volume-query?reportDate={day:%Y%m%d}&format=csv&volumeQueryType=O&symbolType=U&symbol={symbol}&reportType=D&accountType=ALL&productKind=OSTK&porc=BOTH"
            report="quantity,underlying,symbol,actype,porc,exchange,actdate\n"
            if day.weekday()<5:report+=f"200,{symbol},{symbol},C,C,CBOE,{day:%m/%d/%Y}\n100,{symbol},{symbol},M,P,CBOE,{day:%m/%d/%Y}\n"
            put(folder,url,report)

class Service:
    def __init__(self, directory, schedule=False):
        with socket.socket() as sock:
            sock.bind(("127.0.0.1",0))
            port=sock.getsockname()[1]
        self.base=f"http://127.0.0.1:{port}"
        self.process=subprocess.Popen([str(ROOT/"build/reflex-test-server")],cwd=ROOT,
            env={**os.environ,"REFLEX_PORT":str(port),"REFLEX_BIND":"127.0.0.1","REFLEX_SCHEDULE":str(int(schedule)),
                 "REFLEX_DB":str(directory/"archive.db"),"REFLEX_FIXTURES":str(directory/"fixtures")})
        deadline=time.monotonic()+5
        while time.monotonic()<deadline:
            try:
                self.call("/api/collector")
                return
            except OSError:
                if self.process.poll() is not None:break
                time.sleep(.04)
        self.close()
        raise RuntimeError("daemon failed to open")
    def close(self):
        self.process.terminate()
        status = self.process.wait(timeout=15)
        assert status == 0, f"daemon exited with status {status}"
    def call(self, path, body=None, headers=None):
        data=json.dumps(body).encode() if body is not None else None
        h={"Content-Type":"application/json",**(headers or {})}
        with http.open(Request(self.base+path,data=data,headers=h),timeout=20) as resp:
            raw=resp.read()
            return json.loads(raw) if "application/json" in resp.headers.get("Content-Type","") else raw.decode()
    def status(self, expected, *args):
        try:self.call(*args)
        except HTTPError as e:assert e.code==expected,(expected,e.code);return
        raise AssertionError(f"expected HTTP {expected}")

def check_event_pages(service, folder):
    # Include out-of-order filings and two distinct filings on the same day.
    dates = [(PAST - timedelta(days=i)).isoformat() for i in range(42)]
    dates[0], dates[2] = dates[2], dates[0]
    dates[40] = dates[39]
    recent = {"form": ["8-K"] * len(dates), "filingDate": dates,
              "accessionNumber": [f"0000001234-24-{i:06}" for i in range(1, len(dates) + 1)],
              "primaryDocument": ["report.htm"] * len(dates)}
    put(folder, "https://data.sec.gov/submissions/CIK0000001234.json",
        {"name": "TEST", "filings": {"recent": recent}})
    events = service.call("/api/research/filings?symbol=TEST")["data"]["events"]
    assert [e["date"] for e in events] == dates
    path = "/api/archive?type=event&feed=filings%2FTEST"
    first = service.call(path)
    assert len(first["rows"]) == 40 and first["next"] == first["rows"][-1]["id"]
    second = service.call(f"{path}&before={first['next']}")
    assert second["next"] is None
    rows = first["rows"] + second["rows"]
    expected = sorted(((e["date"], e["url"]) for e in events), reverse=True)
    assert [(r["period"], r["source"]) for r in rows] == expected

def check_curve_snapshot():
    # Simulate an older database restored alongside a newer verified snapshot.
    seed = json.loads((ROOT / "server/verified.json").read_bytes())["curve"]
    def ten_date(data):
        return next(m["date"] for m in data["metrics"] if m["id"] == "ten")
    verified = date.fromisoformat(ten_date(seed["data"]))
    old = (verified - timedelta(days=4)).isoformat()
    payload = json.dumps({"metrics": [{"id": "ten", "date": old}]})
    with tempfile.TemporaryDirectory() as path:
        directory = Path(path)
        folder = directory / "fixtures"
        folder.mkdir()
        service = Service(directory)
        try:
            dbpath = directory / "archive.db"
            now = int(time.time() * 1000)
            with sqlite3.connect(dbpath) as db:
                db.execute("INSERT INTO research_feeds(feed_key,payload,checked,success,lease,archive_hash) "
                           "VALUES ('curve',?,?,?,?,?)", (payload, now, seed["time"] - 1, now + 60000, "old"))
            busy = service.call("/api/research/curve")
            assert busy["mode"] == "refreshing" and not busy["archived"]
            assert busy["successAt"] == seed["time"] and ten_date(busy["data"]) == verified.isoformat()
            with sqlite3.connect(dbpath) as db:
                db.execute("UPDATE research_feeds SET lease=0 WHERE feed_key='curve'")
            result = service.call("/api/research/curve")
            assert result["mode"] == "snapshot" and result["archived"] and result["changed"] > 0
            assert result["successAt"] == seed["time"] and ten_date(result["data"]) == verified.isoformat()
            with sqlite3.connect(dbpath) as db:
                saved = db.execute("SELECT payload,success FROM research_feeds WHERE feed_key='curve'").fetchone()
            assert ten_date(json.loads(saved[0])) == verified.isoformat() and saved[1] == seed["time"]
        finally:
            service.close()

def run():
    check_curve_snapshot()
    with tempfile.TemporaryDirectory() as path:
        directory=Path(path); folder=directory/"fixtures";folder.mkdir();fixtures(folder)
        with sqlite3.connect(directory/"archive.db") as db:
            db.executescript((ROOT/"drizzle/0000_typical_wrecker.sql").read_text())
            db.execute("INSERT INTO research_feeds(feed_key, checked) VALUES ('legacy-feed', 42)")
        service=Service(directory)
        try:
            assert "反身性研究台" in service.call("/")
            assert "watchSources" in service.call("/research.mjs")
            service.status(404,"/api/research/nonsense")
            service.status(400,"/api/research/filings?symbol=%2Ftmp")
            service.status(400,"/api/collector",{"runId":-5})
            service.status(403,"/api/collector",{},{"Origin":"https://elsewhere.example"})
            service.status(415,"/api/collector",{},{"Content-Type":"text/plain"})
            assert "TEST" in service.call("/api/collector",{"action":"watch","active":True,"symbol":"TEST"})["symbols"]
            assert "TEST" not in service.call("/api/collector",{"action":"watch","active":False,"symbol":"TEST"})["symbols"]
            before=service.call("/api/collector")["stats"]
            assert before["points"]==0
            check_event_pages(service, folder)
            g="A191RL1Q225SBEA";url=fred_url(g,4)
            periods=[f"{TODAY.year-1}-01-01",f"{TODAY.year-1}-04-01"]
            def data(v):put(folder,url,f"DATE,{g}\n{periods[0]},2\n{periods[1]},{v}\n")
            def expire():
                with sqlite3.connect(directory/"archive.db") as db:db.execute("UPDATE research_feeds SET checked=0 WHERE feed_key='growth'")
            data(3)
            with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
                results=list(pool.map(lambda _:service.call("/api/research/growth"),range(4)))
            assert any(r["mode"]=="live" for r in results)
            assert service.call("/api/research/growth")["mode"]=="cached"
            for value in (4,3):
                data(value);expire();assert service.call("/api/research/growth")["changed"]==1
            revisions=service.call("/api/archive?feed=growth&type=revision&series=gdp")["rows"]
            assert [(r["previous"],r["reading"]) for r in revisions]==[("4","3"),("3","4")]
            file_at(folder,url).unlink();expire();assert service.call("/api/research/growth")["mode"]=="stale"
            data(3);expire()
            dbpath=directory/"archive.db"
            batch=service.call("/api/collector",{})["run"]
            assert batch["total"]==41 and 0<batch["completed"]<41
            run_id=batch["id"]
        finally:service.close()
        service=Service(directory,True)
        try:
            deadline=time.monotonic()+30
            while time.monotonic()<deadline:
                state=service.call("/api/collector")
                if state["clocks"] and state["clocks"][0]["finished"]:break
                time.sleep(.1)
            assert state["clocks"] and state["clocks"][0]["runId"]==run_id,state
            r=service.call(f"/api/collector?runId={run_id}")
            assert r["run"]["completed"]==r["run"]["total"]==41 and r["run"]["warnings"]==0,r["issues"]
            assert r["stats"]["revisions"]==2
            check=service.call("/api/collector",{"runId":run_id})["run"]
            assert check==r["run"]
            first=service.call("/api/archive");second=service.call(f"/api/archive?before={first['next']}")
            assert len(first["rows"])==40 and not {r["id"] for r in first["rows"]}&{r["id"] for r in second["rows"]}
            assert all(x["item"].startswith("event@") for x in service.call("/api/archive?type=event")["rows"])
            financials=service.call("/api/research/fundamentals?symbol=amzn")["data"]
            values={m["id"]:m["value"] for m in financials["metrics"]}
            assert values["revenue"]==3 and values["margin"]==30 and values["fcf"]==.9 and values["eps"]==2.5,values
            for name in ("googleCloud","azure"):
                newest=service.call("/api/research/"+name)["data"]["metrics"][0]
                assert newest["value"]==152.0,(name,newest)
            rate=service.call("/api/research/policyNews")["data"]["metrics"][0]
            assert rate["display"]=="4.25–4.50"
            assert service.call("/api/research/curve")["data"]["metrics"][2]["value"]==20
            with sqlite3.connect(dbpath) as db:
                assert db.execute("SELECT checked FROM research_feeds WHERE feed_key='legacy-feed'").fetchone() == (42,)
                assert db.execute("PRAGMA integrity_check").fetchone() == ("ok",)
            print("PASS: C HTTP routes, all 41 source jobs, watchlist, revisions, concurrent reads, restart, scheduler and archive pagination")
        finally:service.close()
if __name__=="__main__":run()
