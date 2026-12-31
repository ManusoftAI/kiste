// Clicks through the setup page. Started by run.sh
import { chromium } from "./counted.mjs";
const K1="A".repeat(43)+"=", conf=`[Interface]\nPrivateKey = ${K1}\nAddress = 192.168.1.203/24\n[Peer]\nPublicKey = ${K1}\nAllowedIPs = 192.168.1.0/24\nEndpoint = abc.myfritz.net:58000\n`;
const BASE = `http://127.0.0.1:${process.env.PORT}`;
const b = await chromium.launch(), errs=[];
const c = await b.newContext({viewport:{width:390,height:844},locale:"de-DE",colorScheme:"light",deviceScaleFactor:1});
const p = await c.newPage(); p.on("pageerror",e=>errs.push(String(e)));
let bad=0, n=0;
const ok=(name,v)=>{ n++; if(!v){ bad++; console.log("  FAILED",name); } };
p.setDefaultTimeout(8000);
await p.goto(BASE + "/setup");
await p.getByLabel("Code").fill("111111"); await p.getByRole("button",{name:"Weiter"}).click();
await p.getByText("Der Code stimmt nicht.").waitFor(); ok("wrong code",true);
await p.goto("about:blank"); await p.goto(BASE + "/setup#c=123456"); await p.getByRole("heading",{name:"WLAN"}).waitFor(); ok("code from the QR, then gone from the address",!p.url().includes("123456"));
const add=i=>p.getByRole("button",{name:"+ Hinzufügen"}).nth(i).click(), save=()=>p.getByRole("button",{name:"Speichern"}).click();
await add(0); await p.getByLabel("Name des WLANs").fill("Zuhause <b>5G</b>"); await p.getByLabel("Passwort",{exact:true}).fill("kurz"); await save();
await p.getByText("8 bis 64 Zeichen").waitFor();
await p.getByLabel("Passwort",{exact:true}).fill("lang genug"); await save(); await p.getByRole("button",{name:/Ändern: Zuhause/}).waitFor();
ok("name not taken for HTML",await p.locator("main b").count()===0);
await add(0); await p.getByLabel("Name des WLANs").fill("Büro"); await p.getByLabel("Passwort",{exact:true}).fill("bürobüro"); await save(); await p.getByRole("button",{name:"Ändern: Büro"}).waitFor();
await p.getByRole("button",{name:"Ändern: Büro"}).click(); await p.getByLabel("Name des WLANs").fill("Büro 2"); await save(); await p.getByRole("button",{name:"Ändern: Büro 2"}).waitFor(); ok("renamed, no second entry",await p.getByRole("button",{name:/Ändern: Büro/}).count()===1);
await p.getByRole("button",{name:"Ändern: Büro 2"}).click(); await p.getByLabel("Name des WLANs").fill("Büro"); await save(); await p.getByRole("button",{name:"Ändern: Büro",exact:true}).waitFor();
await add(1); await p.getByLabel("Name",{exact:true}).fill("Zuhause"); await p.getByLabel(/^Adresse/).fill("http://192.168.1.27:10041/"); await p.getByLabel("Token").fill("falsch"); await p.getByLabel("Wo steht er?").selectOption({label:"Firma"});
await p.getByRole("button",{name:"Verbindung testen"}).click(); await p.getByText("der Token ist falsch").waitFor(); await p.getByLabel("Token").fill("richtig");
await p.getByRole("button",{name:"Verbindung testen"}).click(); await p.getByText("der Token stimmt").waitFor(); await save();
await p.getByRole("button",{name:"Ändern: Zuhause",exact:true}).waitFor();
await add(1);   // the line of kiste connect in one piece, behind the http:// that is there already, and as the page for the iPhone writes it
for (const [line, host] of [["http://http://mac.local:10041#eins_1-2","mac.local"],["http://192.168.1.9:10041/phone#eins_1-2","192.168.1.9"],["http://mac.local:10041 eins_1-2","mac.local"]]) {
  await p.getByLabel("Token").fill(""); await p.getByLabel(/^Adresse/).fill(line); await p.getByLabel("Token").focus();
  ok("line taken apart: "+host, await p.getByLabel(/^Adresse/).inputValue()===`http://${host}:10041` && await p.getByLabel("Token").inputValue()==="eins_1-2");
}
await p.getByLabel(/^Adresse/).fill("http://"); await p.getByLabel(/^Adresse/).focus(); await p.keyboard.press("End");
await p.evaluate(()=>{ const i=document.activeElement; i.dispatchEvent(new ClipboardEvent("paste",{bubbles:true})); i.setRangeText("http://a.local:10041#zwei"); });
await p.waitForFunction(()=>document.activeElement.value==="http://a.local:10041"); ok("also at once when it is pasted",await p.getByLabel("Token").inputValue()==="zwei");
await p.getByRole("button",{name:"Abbrechen"}).click();
ok("place is in the list",await p.getByText("Firma, http://192.168.1.27:10041").count()===1);
await p.getByRole("button",{name:"Ändern: Zuhause",exact:true}).click(); ok("place stays chosen",await p.getByLabel("Wo steht er?").inputValue()==="work"); await p.getByRole("button",{name:"Abbrechen"}).click();
await p.getByRole("button",{name:"Ändern: WireGuard"}).click(); await p.getByLabel("oder Datei auswählen").setInputFiles({name:"w.conf",mimeType:"text/plain",buffer:Buffer.from(conf)});
await p.waitForFunction(()=>document.querySelector("textarea").value.length>50); await save(); await p.getByText("über abc.myfritz.net, für 192.168.1.0").waitFor(); ok("WireGuard from a file",true);
ok("with WireGuard only for the office",(await p.getByText("mit WireGuard",{exact:true}).count())===1);

ok("no secret in the document",!/lang genug|richtig|AAAAAAA/.test(await p.content()));
await p.getByRole("button",{name:"Ändern: Büro"}).click(); await p.getByRole("button",{name:"Entfernen"}).click(); await p.getByRole("button",{name:/noch einmal/}).click(); await p.getByRole("button",{name:/noch einmal/}).waitFor({state:"detached"}); ok("removing asks first",true);
const sel=p.getByLabel("Sprache der Kiste"); ok("language as in the browser",await sel.inputValue()==="de"); await Promise.all([p.waitForResponse(r=>r.request().method()==="GET"&&r.url().endsWith("/api/setup")),sel.selectOption("en")]); ok("language chosen",await p.getByLabel("Sprache der Kiste").inputValue()==="en"); await p.reload(); await p.goto("about:blank"); await p.goto(BASE + "/setup#c=123456"); ok("language stays",await p.getByLabel("Sprache der Kiste").inputValue()==="en");
await p.getByRole("button",{name:"Fertig und neu starten"}).click(); await p.getByText("Du kannst diese Seite schließen").waitFor();
const d=await b.newContext({viewport:{width:320,height:600},locale:"en-US",colorScheme:"dark"}); const q=await d.newPage(); await q.goto(BASE + "/setup#c=123456"); await q.getByText("Set up the Kiste").waitFor();
ok("narrow without scrolling sideways",await q.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
ok("no script errors "+errs,errs.length===0); await b.close();
console.log(`Setup page in the browser: ${n-bad} of ${n} checks ok`);
process.exit(bad?1:0);
