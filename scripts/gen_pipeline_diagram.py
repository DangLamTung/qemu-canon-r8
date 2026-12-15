import html
EX={'Row → slot': "Makes 4K modes use Canon's factory full-sensor readout instead of the 16:9 one.", 'Timing 24-30p': "Slot 0 reads more rows, so the frame/readout times are copied from Canon's own slot-0 modes.", 'Timing 50p': 'Stock 50p readout time is too short for 4120 rows: the bottom of the frame was cut at ~row 3564.', 'DAF mode': 'Dual-pixel AF mode for slot 0; the stock value hits a 0xFFFFFFFF entry and asserts (line 1757).', 'DAF capture table': 'AF point table for the new readout so AF/DAF read the right sensor area.', 'Readout window': 'Lets the 16:9 movie window read the 3:2 height (4000 rows).', 'Rec size table': 'The movie size every later stage looks up; 2160 becomes the open-gate height.', 'OutImageSize': 'Size of the RAW image leaving the sensor front-end; 4120 = full sensor incl. OB rows.', 'AE grid': 'Exposure metering grid covers the taller frame.', 'SAP ×10 + DefMk': 'Defect-pixel and sensor-correction tables cover all 4120 rows, not just 3496.', 'HIVSHD table select': 'Vertical offset/shading tables for 3:2; the 16:9 tables gave a purple line at y=2227.', 'Orbit blob': 'Register blob in RAM that clips the SAP stage at 3496 rows; raised to full height.', 'SapInOut': 'RAW buffer sizes in/out of the SAP stage (and the small sub-RAW) for 4020 rows.', 'ObInteg (OB)': 'Optical-black integration area; black level is measured over the taller frame.', 'ShadingItg': 'Lens/sensor shading correction grid with more vertical tiles for 4020 rows.', 'ColorCshd': "Colour shading record for the 3:2 height (Canon's own 3:2 values).", 'MvRawPro': 'Movie RAW processing records sized for the full-height RAW.', 'Scaler (Develop)': 'Develop scales 6000 wide → 3840; the output height becomes 2560 instead of 2160.', 'Scaler (MultDirect)': 'Second develop path record, same change, so both bands produce 2560 rows.', 'DevPath': 'Develop routing records for full-frame 4K, so develop takes the taller input.', 'PostDevelop': 'Vertical ratio and crop after develop, recomputed for the new height.', 'LV window': 'Live-view display window shows the whole open-gate frame.', 'AF face canvas': 'AF/face overlay canvas; stock 640×426 draws face boxes too low.', 'OrcaParam H': 'Height Orca writes into the encoder frame; without it only 2160 of 2560 rows are filled.', 'OrcaCtrl H': "Orca controller's 4K height for the codec outputs.", 'MovieRecorder H': 'Height MovieRecorder puts into the recording state / file header.', 'Orca display': 'Display branch that compares against 2160 (optional, ogate.orca_disp).', 'Size class': 'Encoder accepts 3840 × any height as the UHD class instead of rejecting it.', 'Size switch': 'Encoder driver returns 3840 × 2560 as the frame size to encode.', 'Level': '38400 macroblocks/frame exceeds H.264/HEVC level 5.x, so level 6.1 is set.', 'Live sizes': 'Frame size copies already in RAM, updated without a reboot.', 'CodecMgr S8': 'Routes the UHD class to the 8K entry, whose frame ring is big enough.', 'CodecMgr S9 / S10': "Sets that 8K entry's frame size to the open-gate size.", 'Ring depth': 'Fewer frame slots (5) so the bigger frames still fit in Heap 5.', 'M1–M4, CVrmCalc': "Sizes of the encoder's frame, CME and reduced-image buffers for 2560 rows.", 'Heap 5 kind 1': "Uses Canon's larger encoder heap (166 MiB) when 106 MiB is not enough.", 'B1 / B2': 'Bitstream buffers sized for a 3840×2560 10-bit frame.', 'Pool 11': 'Takes the extra B1/B2 memory out of Pool 11.', 'Bitrate': 'Higher bitrate so the 18% larger frame keeps the same quality.', 'Width list (Writer)': 'MP4 writer rejects any width not in its list.', 'Width list (Sender)': 'Same list in the MP4 sender.', 'GetMovieSize': 'Playback accepts 3840 × any height as UHD.', 'GetMovieSizeIndex': 'Without it playback hits ASSERT 5203 (CRASH73.LOG).', 'CheckCompatiTable': 'Playback compatibility check allows odd heights and >120 Mbps.'}
E=html.escape
stages=[
 ("① Sensor readout","og_sensor.c","#3b6ea8",
  "CMOS 6192×4120. Mode row → sensor slot (window, rows) + timing table (frame time).",
  [("P","Row → slot","0xE1393CD0 / CB4","row 13 / row 6: slot 6 → 0"),
   ("P","Timing 24-30p","0xE138D180…","T0/T2/T6 = factory row 11/12"),
   ("P","Timing 50p","0xE138D090…","T2 1060 → 1244"),
   ("P","DAF mode","0xE0C2277C / 7A4","4 → 2"),
   ("C","DAF capture table","0xE1397E48 / 8244","matches slot 0"),
   ("P","Readout window","0xE10349D0 / D4","{5832,3368} → {5832,4000}"),
   ("P","Rec size table","0xE1F80BAC","3840×2160 → 3840×2560")],
  "Same slot 0. Add a 5952×2496 record. Optional: vertical window ≈2600 rows (register unknown).",
  "RAW 6192 × 4120"),
 ("② RAW front-end","og_rawfe.c","#2f8a6a",
  "Every RAW block keeps its own frame size (3496 / 3388 rows).",
  [("P","OutImageSize","0xE1F64788 / 7F8","H 3496 → 4120"),
   ("P","AE grid","0xE13AB650…","3360 → 4000"),
   ("P","SAP ×10 + DefMk","0xE1F61F2C…","3496 → 4120"),
   ("P","HIVSHD table select","0xE0615008…","224 → 264 knots (no purple line)"),
   ("R","Orbit blob","RAM 0x0002269C","clip 3495 → 4119"),
   ("C","SapInOut","0xE1F6C6C8 / CAC4","6048×3388 → ×4020"),
   ("C","ObInteg (OB)","0xE222C83C","3388 → 4020"),
   ("C","ShadingItg","0xE22AB9B0","3388 → 4020"),
   ("P","ColorCshd","0xE1F7251C","3388 → 4020"),
   ("C","MvRawPro","0xE22434E0…","→ 4120 / 4020")],
  "Nothing if full readout. Redo all rows if the vertical window is cut.",
  "RAW 6048 × 4020 active"),
 ("③ Develop / PostDevelop","og_develop.c","#7a5aa6",
  "Demosaic, lens correction, NR; scaler 6000 → 3840 in 2 vertical bands.",
  [("C","Scaler (Develop)","0xE22C3E80","height → 2560"),
   ("C","Scaler (MultDirect)","0xE22D9D50","height → 2560"),
   ("C","DevPath","0xE1042D58 / B228","6 full-frame records"),
   ("R","PostDevelop","RAM 0x0003D1C4…","ratio / crop"),
   ("R","LV window","RAM 0x00022B84…","full height in LV"),
   ("P","AF face canvas","0xE066BF48","W × (W − H/2 − 1)")],
  "Replace the 3840 oversample record with a 1:1 record from 0xE22D4800 → 5952×2496.",
  "YUV 3840 × 2560  (6K: 5952 × 2496)"),
 ("④ Orca","og_orca.c","#b0702c",
  "Reads e01 once, writes LCD/EVF and the encoder CVRAM slot in one run; then Main → 1st → 2nd codec.",
  [("P","OrcaParam H","0xE017E888","2160 → 2560"),
   ("P","OrcaCtrl H","0xE09D1C08…","2160 → 2560"),
   ("P","MovieRecorder H","0xE07BCDE0 / D134","2160 → 2560"),
   ("P","Orca display","0xE09E7A88 / 8154","cmp #2160")],
  "W 3840 → 5952 at 0xE017E8B4; 8K resize branch 0xE09C0854.",
  "YUV frame → CVRAM slot"),
 ("⑤ Encoder","og_encoder.c + og_memory.c","#b03a48",
  "W → size class (3840→3, 7680→5, 8192→6). CodecMgr gives the frame ring (M1) per class.",
  [("P","Size class","0xE05ADABC","any height = class 3"),
   ("P","Size switch","0xE05CF0AC…","3840 × 2560"),
   ("P","Level","0xE2229208…","L5.1/5.2 → L6.1"),
   ("R","Live sizes","RAM 0x00023604…","5 {w,h} pairs"),
   ("P","CodecMgr S8","0xE0902D1C","class 3 → 8K entry"),
   ("P","CodecMgr S9 / S10","0xE0902D60 / 64","8192×4320 → 3840×2560"),
   ("P","Ring depth","0xE0902D7C, 0xE053BBB4","7 → 5"),
   ("P","M1–M4, CVrmCalc","0xE0902C80…, 0xE05E77F8","buffer sizes"),
   ("P","Heap 5 kind 1","0xE0770BCC","106.58 → 166.08 MiB")],
  "S9/S10 → 5952×2496; class must accept W 5952; heap kind 1 required (≈141 MiB).",
  "HEVC / H.264 bitstream"),
 ("⑥ Bitstream","og_memory.c","#5d6b7a",
  "Bitstream buffers B1/B2 in Pool 11.",
  [("P","B1 / B2","0xE05AC300 / 304","21.3 / 17 → 25 / 20 MB"),
   ("P","Pool 11","0xE05AC4A0 / 4C0","−8 MB"),
   ("P","Bitrate","0xE222996C…, 0xE222ACEC…","e.g. 120 → 142 Mbps")],
  "B1/B2 ≈ 37 / 30 MB.",
  "MP4 boxes"),
 ("⑦ MP4 writer → SD","(none today)","#3d7f8f",
  "MovMp4Writer / Sender accept only W = 640…3840, 4096, 7680, 8192; else return 3.",
  [("–","Width list (Writer)","0xE06CAC60…","not needed for 3840"),
   ("–","Width list (Sender)","0xE06B4824…","not needed for 3840")],
  "MUST patch 0xE06CAC88 and 0xE06B4846 → 5952; MovieRecorder W 0xE07BCE14 / D16A.",
  "file on card"),
 ("⑧ In-camera playback","og_encoder.c","#6b6b6b",
  "MovPlayer checks the movie size before playing.",
  [("P","GetMovieSize","0xE0B195DC","accept 3840 × any"),
   ("P","GetMovieSizeIndex","0xE0B19EB6","else ASSERT 5203"),
   ("P","CheckCompatiTable","0xE0B15C98","odd height / >120 Mbps")],
  "Let W 5952 through.",
  None),
]
ram=[("LV RAM — always allocated while LV runs; too small → LV dies","#e8f0f8",
      [("Region 3  127.33 MiB","e00 RAW ring 42.4M×3 → 40M×2 (②)","e01 YUV ring 12.75M×3 → 15M×2 (③→④)"),
       ("Region 4  77.33 MiB","e12 develop 19.5M → 23.6M×3 (③)","")]),
     ("REC RAM — allocated only at REC; too small → LV OK, REC fails","#f8ece8",
      [("Heap 5  106.58 / 166.08 MiB","M1 frame ring 7 → 5 slots (⑤)","M2 CME, M3 reduced, M4"),
       ("Pool 11  482 MiB","B1 / B2 bitstream (⑥)","")])]
slots=[("Sensor slot","①","Readout mode of the CMOS. Stock 4K: slot 6 (6192×3496). ogate: slot 0 (6192×4120)."),
       ("Ring slot","②③④","One frame buffer in e00 / e01 / e12 (MemoryNavigator)."),
       ("CodecMgr size slot","⑤","S8/S9/S10 entry giving the frame-ring W×H; ogate borrows the 8K entry.")]
TAG={"P":("#2b6cb0","ROM patch"),"C":("#2f855a","copy to RAM"),"R":("#b7791f","live RAM"),"–":("#999","—")}
F="font-family='Inter,Helvetica,Arial,sans-serif'"
W=1500; X0=40; BW=900; RX=X0+BW+60; RW=W-RX-40
out=[]; y=40
out.append(f"<text x='{X0}' y='{y}' {F} font-size='26' font-weight='700' fill='#1a202c'>Canon EOS R8 movie pipeline — what ogate patches at each stage</text>")
y+=26; out.append(f"<text x='{X0}' y='{y}' {F} font-size='14' fill='#4a5568'>FW 1.5.0 · stock → ogate 4K (3840×2560) · orange line = what 6K (5952×2496) needs on top</text>")
y+=30
# legend
lx=X0
for k in "PCR":
    c,t=TAG[k]; out.append(f"<rect x='{lx}' y='{y-13}' width='22' height='18' rx='4' fill='{c}'/><text x='{lx+11}' y='{y+1}' {F} font-size='12' font-weight='700' fill='#fff' text-anchor='middle'>{k}</text><text x='{lx+30}' y='{y+1}' {F} font-size='13' fill='#2d3748'>{t}</text>")
    lx+=150
y+=24
RH=40
for (name,fn,col,desc,rows,six,flow) in stages:
    h=36+26+len(rows)*RH+34
    out.append(f"<rect x='{X0}' y='{y}' width='{BW}' height='{h}' rx='10' fill='#fff' stroke='{col}' stroke-width='2'/>")
    out.append(f"<path d='M{X0} {y+10} a10 10 0 0 1 10 -10 h{BW-20} a10 10 0 0 1 10 10 v26 h-{BW} z' fill='{col}'/>")
    out.append(f"<text x='{X0+16}' y='{y+24}' {F} font-size='17' font-weight='700' fill='#fff'>{E(name)}</text>")
    out.append(f"<text x='{X0+BW-16}' y='{y+24}' {F} font-size='13' fill='#fff' text-anchor='end'>{E(fn)}</text>")
    yy=y+36+18
    out.append(f"<text x='{X0+16}' y='{yy}' {F} font-size='13' fill='#4a5568' font-style='italic'>{E(desc)}</text>")
    yy+=8
    for i,(t,a,addr,chg) in enumerate(rows):
        ry=yy+i*RH
        if i%2==0: out.append(f"<rect x='{X0+8}' y='{ry}' width='{BW-16}' height='{RH}' fill='#f7f9fb'/>")
        c,_=TAG[t]
        out.append(f"<rect x='{X0+16}' y='{ry+4}' width='20' height='16' rx='3' fill='{c}'/><text x='{X0+26}' y='{ry+16}' {F} font-size='11' font-weight='700' fill='#fff' text-anchor='middle'>{t}</text>")
        out.append(f"<text x='{X0+46}' y='{ry+16}' {F} font-size='13' fill='#1a202c'>{E(a)}</text>")
        out.append(f"<text x='{X0+250}' y='{ry+16}' font-family='Menlo,Consolas,monospace' font-size='12' fill='#2d3748'>{E(addr)}</text>")
        out.append(f"<text x='{X0+500}' y='{ry+16}' {F} font-size='13' fill='#1a202c'>{E(chg)}</text>")
        out.append(f"<text x='{X0+46}' y='{ry+33}' {F} font-size='12' fill='#718096'>{E(EX.get(a,''))}</text>")
    yy+=len(rows)*RH+6
    out.append(f"<rect x='{X0+8}' y='{yy}' width='{BW-16}' height='22' rx='4' fill='#fff4e5'/>")
    out.append(f"<text x='{X0+16}' y='{yy+15}' {F} font-size='13' fill='#c05621'><tspan font-weight='700'>6K: </tspan>{E(six)}</text>")
    y+=h
    if flow:
        ax=X0+BW//2
        out.append(f"<line x1='{ax}' y1='{y+2}' x2='{ax}' y2='{y+30}' stroke='#4a5568' stroke-width='2' marker-end='url(#ar)'/>")
        out.append(f"<text x='{ax+12}' y='{y+21}' {F} font-size='13' font-weight='600' fill='#4a5568'>{E(flow)}</text>")
        y+=36
    else: y+=10
H=y+20
# right column
ry=130
out.append(f"<text x='{RX}' y='{ry}' {F} font-size='18' font-weight='700' fill='#1a202c'>“Slot” means three things</text>"); ry+=14
for (n,st,d) in slots:
    out.append(f"<rect x='{RX}' y='{ry}' width='{RW}' height='70' rx='8' fill='#f7f9fb' stroke='#cbd5e0'/>")
    out.append(f"<text x='{RX+14}' y='{ry+24}' {F} font-size='15' font-weight='700' fill='#1a202c'>{E(n)} <tspan fill='#718096' font-weight='400'>· stage {st}</tspan></text>")
    # wrap d
    words=d.split(); lines=[];cur=''
    for w in words:
        if len(cur)+len(w)>62: lines.append(cur); cur=w
        else: cur=(cur+' '+w).strip()
    lines.append(cur)
    for j,l in enumerate(lines[:2]): out.append(f"<text x='{RX+14}' y='{ry+44+j*17}' {F} font-size='13' fill='#2d3748'>{E(l)}</text>")
    ry+=80
ry+=20
out.append(f"<text x='{RX}' y='{ry}' {F} font-size='18' font-weight='700' fill='#1a202c'>Mode → tables (4K 25p)</text>"); ry+=14
chain=["4K 25p (imager_mode 0x36)","Mode2Row 0xE0B26EB8 → mode row 13"]
for c in chain:
    out.append(f"<rect x='{RX}' y='{ry}' width='{RW}' height='30' rx='6' fill='#edf2f7'/><text x='{RX+12}' y='{ry+20}' {F} font-size='13' fill='#1a202c'>{E(c)}</text>"); ry+=38
for (t,v) in [("row→slot 0xE1393C9C","slot 6 → 0"),("timing 0xE138D…","row 11/12 values"),("OutImageSize col 13","3496 → 4120"),("daf_mode 0xE0C22778","4 → 2"),("HIVSHD select 0xE0615008","224 → 264 knots")]:
    out.append(f"<path d='M{RX+16} {ry-8} v20 h14' fill='none' stroke='#a0aec0' stroke-width='1.5'/>")
    out.append(f"<text x='{RX+36}' y='{ry+16}' font-family='Menlo,Consolas,monospace' font-size='12' fill='#2d3748'>{E(t)}</text><text x='{RX+RW-8}' y='{ry+16}' {F} font-size='13' fill='#2b6cb0' text-anchor='end'>{E(v)}</text>")
    ry+=26
ry+=30
out.append(f"<text x='{RX}' y='{ry}' {F} font-size='18' font-weight='700' fill='#1a202c'>Where the frames live</text>"); ry+=14
for (t,bg,rows) in ram:
    hh=30+len(rows)*62
    out.append(f"<rect x='{RX}' y='{ry}' width='{RW}' height='{hh}' rx='8' fill='{bg}' stroke='#cbd5e0'/>")
    out.append(f"<text x='{RX+12}' y='{ry+20}' {F} font-size='12' font-weight='700' fill='#4a5568'>{E(t)}</text>")
    k=ry+30
    for (n,a,b) in rows:
        out.append(f"<rect x='{RX+10}' y='{k}' width='{RW-20}' height='54' rx='6' fill='#fff'/>")
        out.append(f"<text x='{RX+20}' y='{k+18}' {F} font-size='13' font-weight='700' fill='#1a202c'>{E(n)}</text>")
        out.append(f"<text x='{RX+20}' y='{k+34}' {F} font-size='12' fill='#2d3748'>{E(a)}</text>")
        if b: out.append(f"<text x='{RX+20}' y='{k+49}' {F} font-size='12' fill='#2d3748'>{E(b)}</text>")
        k+=62
    ry+=hh+12
ry+=20
out.append(f"<text x='{RX}' y='{ry}' {F} font-size='18' font-weight='700' fill='#1a202c'>Biggest 6K risks</text>"); ry+=10
for r in ["Region 3 RAM: e01 22.5 MiB/slot, ×2 just fits, ×3 does not","Encoder width: 5952 accepted, or 5888 needed?","MP4 width list: hard reject without the 2 patches"]:
    ry+=24; out.append(f"<circle cx='{RX+8}' cy='{ry-4}' r='4' fill='#c05621'/><text x='{RX+20}' y='{ry}' {F} font-size='13' fill='#2d3748'>{E(r)}</text>")
H=max(H,ry+30)
svg=f"<svg xmlns='http://www.w3.org/2000/svg' width='{W}' height='{H}' viewBox='0 0 {W} {H}'><defs><marker id='ar' markerWidth='10' markerHeight='10' refX='5' refY='5' orient='auto'><path d='M0,0 L10,5 L0,10 z' fill='#4a5568'/></marker></defs><rect width='100%' height='100%' fill='#ffffff'/>"+''.join(out)+"</svg>"
open('analysis/R8_MOVIE_PIPELINE.svg','w').write(svg)
print(W,H)
