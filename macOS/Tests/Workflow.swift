import AppKit
import ImageIO
@main enum Test {
    // Minimal uncompressed Sony TIFF with four samples per pixel, no
    // embedded JPEG or maker notes. Exercises ARQ routing and full decode.
    private static func syntheticARQ() -> Data {
        let w=512, h=320
        let entries=[
            [256,4,1,w], [257,4,1,h], [258,3,4,170], [259,3,1,1],
            [262,3,1,32892], [271,2,5,178], [272,2,10,183], [273,4,1,193],
            [274,3,1,1], [277,3,1,4], [278,4,1,h], [279,4,1,w*h*8], [284,3,1,1]
        ]
        var data=Data([73,73,42,0,8,0,0,0])
        func put(_ value:Int, _ bytes:Int) {
            for i in 0..<bytes {data.append(UInt8(truncatingIfNeeded:value>>(i*8)))}
        }
        put(entries.count,2)
        for e in entries {put(e[0],2);put(e[1],2);put(e[2],4);put(e[3],4)}
        put(0,4)
        for _ in 0..<4 {put(16,2)}
        data.append(contentsOf:"SONY\0ILCE-7RM3\0".utf8)
        precondition(data.count==193)
        data.append(Data(repeating:7,count:w*h*8))
        return data
    }

    private static func checkCameraFiles() throws {
        let fm=FileManager.default
        let dir=fm.temporaryDirectory.appendingPathComponent(UUID().uuidString,isDirectory:true)
        try fm.createDirectory(at:dir,withIntermediateDirectories:false)
        defer {try? fm.removeItem(at:dir)}
        // Independent of the application set so removing an extension fails.
        let expected="cr3 cr2 crw arw arq srf sr2 nef nrw raf rw2 raw rwl orf pef dng 3fr fff iiq mos mrw x3f erf kdc dcr srw rwz mef gpr ari".split(separator:" ").map(String.init)
        precondition(rawTypes.isDisjoint(with:standardTypes))
        var names=Set<String>()
        for (index,ext) in expected.enumerated() {
            let suffix=ext.prefix(1).uppercased()+ext.dropFirst()
            let file=dir.appendingPathComponent("相机-\(index).\(suffix)")
            precondition(file.supportsRawRecovery && MediaScope.raw.accepts(file))
            try (ext=="arq" ? syntheticARQ() : Data()).write(to:file)
            names.insert(file.lastPathComponent)
            if ext=="arq" {
                let photo=Photo(file,Options())
                precondition(photo.image != nil && !photo.previewOnly && photo.error.isEmpty,
                             "ARQ full decode failed: \(photo.error)")
            }
        }
        for ext in ["JPG","heic","png","xmp","mov","mp4","zip","txt"] {
            let other=dir.appendingPathComponent("other."+ext)
            precondition(!other.isRAW && !other.supportsRawRecovery)
            try Data().write(to:other)
        }
        let folder=try FolderFiles(dir)
        let raw=folder.images.filter(MediaScope.raw.accepts)
        precondition(Set(raw.map(\.lastPathComponent))==names)
        precondition(folder.images.count==names.count+3)
        print("PASS folder scan for \(names.count) RAW suffixes and synthetic four-channel Sony ARQ")
    }

    static func main() throws {
        try checkCameraFiles()
        var opts=Options()
        precondition(opts.settings.exposureEV==0 && Options.evText(opts.ev)=="0.00 EV")
        precondition(Options.evNumber(-0.0)=="0.00" && Options.evNumber(0.6)=="+0.60")
        precondition(opts.evPresets.filter{$0==0}.count==1 && Set(opts.evPresets).count==opts.evPresets.count)
        let afterSave=try JSONDecoder().decode(Options.self,from:JSONEncoder().encode(opts))
        precondition(afterSave.ev==0 && afterSave.settings.tone==2 && afterSave.settings.metal)
        precondition(afterSave.settings.sharpenAmount==65)
        var alternate=opts
        alternate.sharpenAmount=99
        let restored=try JSONDecoder().decode(Options.self,from:JSONEncoder().encode(alternate))
        precondition(restored.settings.sharpenAmount==99 && !opts.canReExpose(as:restored))
        alternate.sharpenAmount=0
        precondition(!alternate.settings.sharpen && alternate.settings.sharpenAmount==0)
        alternate.sharpen.toggle()
        precondition(alternate.settings.sharpenAmount==99)
        alternate.sharpenAmount=1000
        precondition(alternate.settings.sharpenAmount==120)
        alternate.sharpenAmount=65
        alternate.prefetch.toggle();alternate.histogram.toggle();alternate.key="m"
        precondition(opts.rendersLike(alternate))
        alternate.ev=0.4
        precondition(!opts.rendersLike(alternate) && opts.canReExpose(as:alternate))
        print("PASS Alder at neutral exposure, adjustable sharpening, bounds and render-cache matching")
        let defaults=try JSONEncoder().encode(opts)
        var legacy=try JSONSerialization.jsonObject(with:defaults) as! [String:Any]
        precondition(legacy["useEngine3"] == nil && opts.settings.engine3)
        precondition(opts.settings.sharpen)
        legacy["useEngine3"]=false
        legacy["metal"]=false
        legacy["demosaic"]=false
        legacy["sharpen"]=false
        let recovered=try JSONDecoder().decode(Options.self,from:JSONSerialization.data(withJSONObject:legacy))
        precondition(recovered.settings.engine3 && !recovered.settings.sharpen)
        precondition(recovered.settings.metal && recovered.settings.demosaic && recovered.settings.tone==2)
        precondition(!opts.canReExpose(as:recovered))
        legacy["sharpen"]=true
        for thirds in -3...3 {
            legacy["exposureThirds"]=thirds
            let data=try JSONSerialization.data(withJSONObject:legacy)
            opts=try JSONDecoder().decode(Options.self,from:data)
            precondition(opts.settings.engine3 && opts.ev==Double(thirds)/3 && opts.evPresets.contains(0.60))
            opts.ev=0.6
            let saved=try JSONEncoder().encode(opts)
            let restored=try JSONDecoder().decode(Options.self,from:saved)
            precondition(restored.settings.exposureEV==0.6)
        }
        for n in stride(from:5,through:-11,by:-1){
            opts.stepExposure(-1)
            precondition(opts.ev==max(-1,Double(n)/10))
        }
        for n in -9...11 {
            opts.stepExposure(1)
            precondition(opts.ev==min(1,Double(n)/10))
        }
        precondition(Options.parseExposure(" +0.45 EV ")==0.45)
        precondition(Options.parseExposure("−0,35") == -0.35)
        for value in ["1.01","-1.1","1e-2","nan","inf","--","","+","0.5a","0..5"] {
            precondition(Options.parseExposure(value)==nil)
        }
        var changed=Options()
        changed.ev=0.45;changed.stepExposure(1)
        precondition(changed.ev==0.55 && Options().canReExpose(as:changed))
        changed.sharpen.toggle()
        precondition(!Options().canReExpose(as:changed))
        print("PASS 0.00 EV default, legacy settings, bounds and 0.10 EV controls")
        let dir=URL(fileURLWithPath:FileManager.default.currentDirectoryPath).appendingPathComponent(".build/fixtures")
        let sample=dir.appendingPathComponent("测试 01.dng")
        let tsv=dir.appendingPathComponent(UUID().uuidString+".tsv")
        let m=Marks(file:tsv)
        try m.set(Mark(stars:5,keep:true),for:sample)
        let next=Marks(file:tsv)
        precondition(next[sample]==Mark(stars:5,keep:true))
        try next.set(Mark(stars:3,keep:false),for:sample)
        precondition(Marks(file:tsv)[sample]==Mark(stars:3,keep:false))
        try FileManager.default.removeItem(at:tsv)
        print("PASS atomic TSV and independent mark persistence")
        let cancelled=RLRequest()
        cancelled.cancel()
        precondition(cancelled.decode(sample.path,settings:Options().settings).image == nil)
        precondition(RLRequest().decode(sample.path,settings:Options().settings).image != nil)
        print("PASS cancelled request is isolated from subsequent decode")
        let q=OperationQueue()
        q.maxConcurrentOperationCount=2
        for n in 1...4 {
            q.addOperation {
                let file=dir.appendingPathComponent("测试 0\(n).dng")
                let thumb=thumbnail(file,edge:290)
                precondition(thumb != nil && max(thumb!.width,thumb!.height)==290)
                precondition((thumb!.width>thumb!.height)==(n%2==1))
                let full=Photo(file,Options())
                precondition(full.image != nil && full.hist.count==1024)
                print("PASS worker thread DNG \(n), thumbnail \(thumb!.width) × \(thumb!.height)")
            }
        }
        q.waitUntilAllOperationsAreFinished()
        let files=(1...4).map{dir.appendingPathComponent(String(format:"测试 %02d.dng",$0))}
        let pipe=Pipeline()
        func waitFor(_ ready:()->Bool) {
            let end=Date().addingTimeInterval(10)
            while !ready() && Date()<end {RunLoop.current.run(until:Date().addingTimeInterval(0.01))}
            precondition(ready())
        }
        // Include cancellation before the foreground can signal unpack completion.
        for i in 0..<16 {
            pipe.load([files[i%4],files[(i+1)%4]],options:Options()){_,_ in}
            if i.isMultiple(of:3){pipe.clear()}
        }
        pipe.clear()
        var complete=Set<URL>()
        pipe.load(files,options:Options()) {url,photo in
            precondition(photo.image != nil && !photo.previewOnly)
            complete.insert(url)
        }
        waitFor{complete.count==4}
        let cached=pipe.ready(files[0],options:Options())!
        var adjusted=Options()
        adjusted.ev=0.15
        pipe.clear(resetThumbs:false,retainForExposure:true)
        precondition(pipe.ready(files[0],options:adjusted)==nil)
        precondition(pipe.ready(files[0],options:Options())===cached)
        pipe.cache.removeAllObjects()
        var reused=false
        pipe.load([files[0]],options:Options(),source:cached){_,photo in reused = photo===cached}
        waitFor{reused}
        print("PASS EV cache isolation and active-frame reuse after eviction")
        pipe.clear()
        let missing=dir.appendingPathComponent("not-present.nef")
        pipe.load([missing,files[0]],options:Options()){url,photo in
            if url==missing {precondition(photo.image==nil)}else{precondition(photo.image != nil)}
            complete.insert(url)
        }
        waitFor{complete.contains(missing) && pipe.cache.object(forKey:files[0] as NSURL) != nil}
        pipe.clear()
        print("PASS rapid prefetch cancellation, overlapping decode, failed foreground recovery")
        let icon=URL(fileURLWithPath:"../docs/RawLens.png")
        let png=Photo(icon,Options())
        guard let source=CGImageSourceCreateWithURL(icon as CFURL,nil),
              let props=CGImageSourceCopyPropertiesAtIndex(source,0,nil) as? [String:Any],
              let width=props[kCGImagePropertyPixelWidth as String] as? Int,
              let height=props[kCGImagePropertyPixelHeight as String] as? Int else {
            fatalError("Missing or unreadable icon")
        }
        precondition(png.image?.width==width && png.image?.height==height && png.hist.count==1024)
        print("PASS ImageIO")
        precondition(URL(fileURLWithPath:"sample.NeF").supportsRawRecovery)
        precondition(URL(fileURLWithPath:"sample.cR3").supportsRawRecovery)
        precondition(sample.supportsRawRecovery && !png.previewOnly)
        precondition(!URL(fileURLWithPath:"a.jpg").supportsRawRecovery)
        for ext in rawTypes {precondition(URL(fileURLWithPath:"a."+ext.uppercased()).supportsRawRecovery)}
        var compatibility=Options()
        precondition(!compatibility.systemRaw)
        compatibility.systemRaw=true
        let stored=try JSONEncoder().encode(compatibility)
        let roundTrip=try JSONDecoder().decode(Options.self,from:stored)
        precondition(roundTrip.settings.preferSystem && roundTrip.ev==Options.defaultEV)
        for suffix in ["NEF","CR3","DNG","ARW","ARQ","RAF","RW2","X3F","ORF","PEF","3FR","IIQ"] {
            let invalid=dir.appendingPathComponent(UUID().uuidString+"."+suffix)
            defer {try? FileManager.default.removeItem(at:invalid)}
            try Data("not a photo".utf8).write(to:invalid)
            let failed=Photo(invalid,Options())
            precondition(failed.image==nil && !failed.previewOnly && !failed.error.isEmpty)
            let aborted=Photo(invalid,compatibility,request:cancelled)
            precondition(aborted.image==nil && !aborted.previewOnly && aborted.error=="cancelled")
        }
        print("PASS RAW routing, preferences, invalid input and cancellation")
        for argument in CommandLine.arguments.dropFirst() {
            let file=URL(fileURLWithPath:argument)
            if !file.supportsRawRecovery {
                print("SKIP non-RAW filename extension: \(file.pathExtension)")
                continue
            }
            let cancelledPhoto=Photo(file,compatibility,request:cancelled)
            precondition(cancelledPhoto.image == nil && !cancelledPhoto.previewOnly)
            for system in [false,true] {
                autoreleasepool {
                    var settings=Options()
                    settings.systemRaw=system
                    let result=Photo(file,settings)
                    guard let image=result.image else {fatalError(result.error)}
                    let count=result.previewOnly ? 512*512 : image.width*image.height
                    precondition(result.hist.count==1024 && result.previewOnly == !result.error.isEmpty)
                    for c in 0..<4 {
                        precondition(result.hist[c*256..<(c+1)*256].reduce(0,+)==count)
                    }
                    if result.previewOnly {
                        precondition(!result.systemRaw && result.gain==0)
                    } else {
                        precondition(result.gain>0)
                    }
                    print("PASS \(file.pathExtension) \(result.previewOnly ? "embedded preview" : "full decode") \(result.engine) \(image.width)×\(image.height)")
                }
            }
        }
    }
}
