"""Run with Python, playwright and Chrome: python verify.py

Reads the sibling HTML, drives Chrome's touch input, and writes a JSON report.
Timing boundary cases use explicit CDP event timestamps, independent of CPU load.
"""
import json
from datetime import datetime, timezone
from pathlib import Path
from playwright.sync_api import sync_playwright

root = Path(__file__).resolve().parent
results = []


def run_layout(browser, width, height, dpr):
    page = browser.new_page(viewport={"width": width, "height": height},
                            device_scale_factor=dpr, has_touch=True)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto((root / "index.html").as_uri())
    cdp = page.context.new_cdp_session(page)
    # Input earlier than the navigation origin can be clamped to zero.
    clock = round(page.evaluate("performance.timeOrigin + performance.now()")) + 10
    initial_count = len(results)

    def touch(kind, points=(), ms=1):
        nonlocal clock
        clock += ms
        cdp.send("Input.dispatchTouchEvent", dict(type=kind, timestamp=clock/1000,
                 touchPoints=[dict(x=x, y=y, id=i+1) for i, (x,y) in enumerate(points)]))

    def center(selector, index):
        b = page.locator(selector).nth(index).bounding_box()
        return b["x"] + b["width"] / 2, b["y"] + b["height"] / 2

    def line(start, end, n=10, ms=15):
        for k in range(1, n+1):
            touch("touchMove", [tuple(a+(b-a)*k/n for a,b in zip(start,end))], ms)

    def begin(mode):
        page.locator("#"+mode).click()
        selector, n = (".row",3) if mode=="drag" else ("circle",4)
        return [center(selector,i) for i in range(n)]

    def touch_ids(kind, id_points=(), ms=1):
        nonlocal clock
        clock += ms
        cdp.send("Input.dispatchTouchEvent", dict(type=kind, timestamp=clock/1000,
                 touchPoints=[dict(x=x, y=y, id=pid) for pid, (x, y) in id_points]))

    def dual_line(a0, a1, b0, b1, n=10, ms=15):
        for k in range(1, n+1):
            pa = tuple(u + (v - u) * k / n for u, v in zip(a0, a1))
            pb = tuple(u + (v - u) * k / n for u, v in zip(b0, b1))
            touch_ids("touchMove", [(1, pa), (2, pb)], ms)

    def check(name, ok, reason=None):
        status = page.locator("#status")
        assert status.get_attribute("data-ok")==str(ok).lower(), (name,status.inner_text(),page.evaluate("reports.at(-1)?.events.map(e=>e.ms)"))
        if reason: assert reason in status.inner_text(), (name,status.inner_text(),page.evaluate("reports.at(-1)?.events.map(e=>e.ms)"))
        results.append(dict(layout=[width,height,dpr],case=name,expected_accept=ok,
                            verdict=status.inner_text()))

    def drag(delay_ms, *, wrong=False):
        a,b,c = begin("drag")
        touch("touchStart",[a])
        target = b if wrong else c
        line(a,target,n=2,ms=delay_ms)
        touch("touchEnd")

    # First movement crosses slop and enters row B at exactly delay_ms.
    for ms,ok in [(649,False),(650,True),(651,True)]:
        drag(ms)
        recorded_ms=page.evaluate("""(() => {
            const events = reports.at(-1).events;
            return events.find(e => e.type === 'pointermove').timeStamp - events[0].timeStamp;
        })()""")
        assert abs(recorded_ms-ms)<=0.2,(ms,recorded_ms)
        # The event clock can land fractionally below a CDP timestamp request.
        # Verify the threshold using the input actually received by the page.
        ok = recorded_ms >= 650
        check("hold_"+str(ms),ok)
        results[-1]["first_move_ms"]=recorded_ms
        assert page.locator(".row").all_text_contents()==(["B","C","A"] if ok else ["A","B","C"])
    drag(700,wrong=True);check("wrong_drop",False)
    a,b,c=begin("drag")
    touch("touchStart",[a]); touch("touchMove",[c],700); touch("touchEnd")
    check("teleport_across_list",False)
    a,b,c=begin("drag")
    touch("touchStart",[a]); touch("touchMove",[(a[0]+6,a[1])],100)
    line(a,c,10,600);touch("touchEnd");check("small_initial_jitter",True)
    a,b,c=begin("drag")
    touch("touchStart",[a]);touch("touchMove",[(a[0]+15,a[1])],100)
    line(a,c,10,700);touch("touchEnd");check("excess_initial_jitter",False,"之前")
    a,b,c=begin("drag")
    touch("touchStart",[b]);line(b,c,5,700);touch("touchEnd");check("wrong_start",False,"起点")
    a,b,c=begin("drag")
    touch("touchStart",[a]);touch("touchStart",[a,center("h1",0)])
    line(a,c,10,700);touch("touchEnd");check("secondary_contact_outside_arena",False,"第二")

    def path(mode, hold=0, stop=0, variation=""):
        a,b,c,d=begin(mode)
        touch("touchStart",[a])
        if variation=="cancel":
            touch("touchCancel");return
        if variation=="cut":
            line(a,d);touch("touchEnd");return
        if variation=="sparse":
            for p in (b,c,d):touch("touchMove",[p],250)
            touch("touchEnd");return
        if variation=="early_lift":
            line(a,b);touch("touchEnd");return
        # Jump time between DOWN and first displacement, not between all samples.
        first=tuple(x+(y-x)*.1 for x,y in zip(a,b))
        touch("touchMove",[first],hold or 12);line(first,b)
        if variation=="outside":
            touch("touchMove",[(c[0],b[1])])
        first=tuple(x+(y-x)*.15 for x,y in zip(b,c))
        touch("touchMove",[first],stop or 12);line(first,c)
        line(c,d)
        if variation=="leave_end":line(d,c)
        touch("touchEnd")

    for v,ok in [("",True),("cut",False),("sparse",False),("early_lift",False),
                 ("outside",False),("leave_end",False),("cancel",False)]:
        path("path",variation=v);check("path_"+(v or "valid"),ok)
    for name,hold,stop,ok in [("valid",710,470,True),("no_hold",20,470,False),
                              ("no_stop",710,20,False),("recovery",710,470,True)]:
        path("relay",hold,stop);check("relay_"+name,ok)

    # Exact stop boundary: enter gate 2 at its center in one final short step,
    # then leave its radius in one move. Use mid-leg samples on every leg.
    for ms,ok in [(399,False),(400,True),(401,True)]:
        a,b,c,d=begin("relay");touch("touchStart",[a])
        mid=lambda u,v:tuple((x+y)/2 for x,y in zip(u,v))
        touch("touchMove",[mid(a,b)],700);touch("touchMove",[b],30)
        touch("touchMove",[mid(b,c)],ms);touch("touchMove",[c],30)
        touch("touchMove",[mid(c,d)],30);touch("touchMove",[d],30);touch("touchEnd")
        dwell=page.evaluate("reports.at(-1).dwellMs")
        assert abs(dwell-ms)<=0.2,(ms,dwell)
        check("stop_"+str(ms),dwell>=400)
        results[-1]["observed_dwell_ms"]=round(dwell,2)
    # Reinitializing the UI during a gesture must record an interrupted run
    # and must not let a late UP or timer complete the next run.
    a,b,c=begin("drag");touch("touchStart",[a])
    page.locator("#reset").evaluate("(button)=>button.click()")
    touch("touchEnd")
    prior=page.evaluate("({passed:reports.at(-1).passed, reason:reports.at(-1).reason})")
    assert not prior["passed"] and prior["reason"]=="测试被重置"
    assert page.locator("#status").get_attribute("data-ok")==""
    results.append(dict(layout=[width,height,dpr],case="reset_during_hold",expected_accept=False,verdict=prior["reason"]))
    a,b,c,d=begin("relay");touch("touchStart",[a])
    page.set_viewport_size({"width":height,"height":width})
    page.wait_for_function("document.querySelector('#status').dataset.ok==='false'")
    touch("touchEnd");check("resize_during_contact",False,"尺寸改变")
    page.set_viewport_size({"width":width,"height":height})
    page.wait_for_timeout(80)
    for n in range(5):
        path("path",variation="cancel");check("repeat_cancel_"+str(n),False)
        path("relay",710,470);check("repeat_recover_"+str(n),True)

    # Two-finger pinch-out (zoom in) scenarios (circles order: A1, A2, B1, B2).
    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, a2, b1, b2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_valid", True)
    assert page.evaluate("reports.at(-1).scaleRatio") >= 1.8

    # Swapped finger order (pointer 1 on B1, pointer 2 on A1) must still pass.
    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, b1), (2, a1)])
    dual_line(b1, b2, a1, a2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_swapped_fingers", True)

    # Exact SYNC_MS (250 ms) arrival skew boundary: 249, 250, 251 ms.
    for skew_ms in (249, 250, 251):
        a1, a2, b1, b2 = begin("pinch")
        touch_ids("touchStart", [(1, a1)], 10)
        touch_ids("touchStart", [(1, a1), (2, b1)], skew_ms)
        dual_line(a1, a2, b1, b2, n=8, ms=15)
        touch_ids("touchEnd", [], 15)
        obs = page.evaluate("""(() => {
            const downs = reports.at(-1).events.filter(e => e.type === 'pointerdown');
            return downs[1].timeStamp - downs[0].timeStamp;
        })()""")
        assert abs(obs - skew_ms) <= 0.2, (skew_ms, obs)
        check("pinch_down_sync_" + str(skew_ms), obs <= 250, None if obs <= 250 else "按下时间差")
        results[-1]["observed_down_skew_ms"] = round(obs, 2)

    # Exact SYNC_MS (250 ms) release skew boundary: 249, 250, 251 ms.
    for skew_ms in (249, 250, 251):
        a1, a2, b1, b2 = begin("pinch")
        touch_ids("touchStart", [(1, a1), (2, b1)], 10)
        dual_line(a1, a2, b1, b2, n=8, ms=15)
        touch_ids("touchEnd", [(2, b2)], 15)
        touch_ids("touchEnd", [], skew_ms)
        obs = page.evaluate("""(() => {
            const ups = reports.at(-1).events.filter(e => e.type === 'pointerup');
            return ups[1].timeStamp - ups[0].timeStamp;
        })()""")
        assert abs(obs - skew_ms) <= 0.2, (skew_ms, obs)
        check("pinch_up_sync_" + str(skew_ms), obs <= 250, None if obs <= 250 else "抬起时间差")
        results[-1]["observed_up_skew_ms"] = round(obs, 2)

    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1)])
    line(a1, a2, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_single_finger", False, "双指")

    a1, a2, b1, b2 = begin("pinch")
    bad_a1 = (a1[0], a1[1] - 60)
    touch_ids("touchStart", [(1, bad_a1), (2, b1)])
    dual_line(bad_a1, a2, b1, b2, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_wrong_start", False, "起点")

    a1, a2, b1, b2 = begin("pinch")
    mid_a = ((a1[0] + a2[0]) / 2, a1[1])
    mid_b = ((b1[0] + b2[0]) / 2, b1[1])
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, mid_a, b1, mid_b, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_insufficient_spread", False)

    # Sparse / teleporting directly from start gates to end gates without interior moves.
    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchMove", [(1, a2), (2, b2)], 100)
    touch_ids("touchEnd", [], 20)
    check("pinch_sparse", False, "中间移动")

    # One finger veers outside corridor mid-pinch.
    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchMove", [(1, (mid_a[0], mid_a[1] - 45)), (2, mid_b)], 40)
    dual_line((mid_a[0], mid_a[1] - 45), a2, mid_b, b2, n=5, ms=20)
    touch_ids("touchEnd", [], 20)
    check("pinch_out_of_lane", False, "偏离")

    # Second finger lands outside arena (on h1).
    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1)])
    touch_ids("touchStart", [(1, a1), (2, center("h1", 0))], 20)
    line(a1, a2, n=5, ms=20)
    touch_ids("touchEnd", [], 20)
    check("pinch_second_outside_arena", False, "测试区外")

    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, mid_a, b1, mid_b, n=5, ms=20)
    touch_ids("touchEnd", [(2, mid_b)], 20)
    touch_ids("touchMove", [(2, b2)], 20)
    touch_ids("touchEnd", [], 20)
    check("pinch_early_lift_one", False, "提前")

    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchStart", [(1, a1), (2, b1), (3, ((a1[0] + b1[0]) / 2, a1[1]))], 10)
    dual_line(a1, a2, b1, b2, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_third_finger", False, "第三")

    # Viewport resize during active two-finger pinch.
    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    page.set_viewport_size({"width": height, "height": width})
    page.wait_for_function("document.querySelector('#status').dataset.ok==='false'")
    touch_ids("touchEnd", [])
    check("pinch_resize_mid", False, "尺寸改变")
    page.set_viewport_size({"width": width, "height": height})
    page.wait_for_timeout(80)

    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchCancel", [], 20)
    check("pinch_cancel", False, "取消")

    a1, a2, b1, b2 = begin("pinch")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, a2, b1, b2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("pinch_recover", True)

    # Two-finger pinch-in (zoom out / contract) scenarios.
    a1, a2, b1, b2 = begin("pinchin")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, a2, b1, b2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("pinchin_valid", True)
    ratio_in = page.evaluate("reports.at(-1).scaleRatio")
    assert 0 < ratio_in <= 0.55, ratio_in

    a1, a2, b1, b2 = begin("pinchin")
    touch_ids("touchStart", [(1, b1), (2, a1)])
    dual_line(b1, b2, a1, a2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("pinchin_swapped_fingers", True)

    a1, a2, b1, b2 = begin("pinchin")
    mid_a = ((a1[0] + a2[0]) / 2, a1[1])
    mid_b = ((b1[0] + b2[0]) / 2, b1[1])
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, mid_a, b1, mid_b, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("pinchin_insufficient_contract", False)

    a1, a2, b1, b2 = begin("pinchin")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchMove", [(1, a2), (2, b2)], 100)
    touch_ids("touchEnd", [], 20)
    check("pinchin_sparse", False, "中间移动")

    a1, a2, b1, b2 = begin("pinchin")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchMove", [(1, (mid_a[0], mid_a[1] + 45)), (2, mid_b)], 40)
    dual_line((mid_a[0], mid_a[1] + 45), a2, mid_b, b2, n=5, ms=20)
    touch_ids("touchEnd", [], 20)
    check("pinchin_out_of_lane", False, "偏离")

    a1, a2, b1, b2 = begin("pinchin")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchCancel", [], 20)
    check("pinchin_cancel", False, "取消")

    a1, a2, b1, b2 = begin("pinchin")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, a2, b1, b2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("pinchin_recover", True)

    # Two-finger parallel swipe scenarios (circles order: A1, A2, B1, B2).
    a1, a2, b1, b2 = begin("twoswipe")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, a2, b1, b2, n=10, ms=20)
    touch_ids("touchEnd", [])
    check("twoswipe_valid", True)

    a1, a2, b1, b2 = begin("twoswipe")
    touch_ids("touchStart", [(1, a1)])
    line(a1, a2, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("twoswipe_single_finger", False, "双指")

    a1, a2, b1, b2 = begin("twoswipe")
    center_top = ((a2[0] + b2[0]) / 2, a2[1])
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, (center_top[0] - 8, a2[1]), b1, (center_top[0] + 8, b2[1]), n=8, ms=20)
    touch_ids("touchEnd", [])
    check("twoswipe_converge", False)

    # Two-finger swipe diverging (spreading apart > 1.55x).
    a1, a2, b1, b2 = begin("twoswipe")
    span0 = abs(b1[0] - a1[0])
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, (max(4, a2[0] - span0 * 0.38), a2[1]),
              b1, (min(width - 4, b2[0] + span0 * 0.38), b2[1]), n=8, ms=20)
    touch_ids("touchEnd", [])
    check("twoswipe_diverge", False)

    # Two-finger swipe sparse / teleporting without interior move samples.
    a1, a2, b1, b2 = begin("twoswipe")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchMove", [(1, a2), (2, b2)], 100)
    touch_ids("touchEnd", [], 20)
    check("twoswipe_sparse", False, "中间移动")

    # One finger veers outside its parallel corridor.
    a1, a2, b1, b2 = begin("twoswipe")
    mid_a = (a1[0], (a1[1] + a2[1]) / 2)
    mid_b = (b1[0], (b1[1] + b2[1]) / 2)
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchMove", [(1, (mid_a[0] - 42, mid_a[1])), (2, mid_b)], 40)
    dual_line((mid_a[0] - 42, mid_a[1]), a2, mid_b, b2, n=5, ms=20)
    touch_ids("touchEnd", [], 20)
    check("twoswipe_out_of_lane", False, "偏离")

    a1, a2, b1, b2 = begin("twoswipe")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    dual_line(a1, mid_a, b1, mid_b, n=5, ms=20)
    touch_ids("touchEnd", [(2, mid_b)], 20)
    touch_ids("touchMove", [(2, b2)], 20)
    touch_ids("touchEnd", [], 20)
    check("twoswipe_early_lift_one", False, "提前")

    a1, a2, b1, b2 = begin("twoswipe")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    touch_ids("touchStart", [(1, a1), (2, b1), (3, center("h1", 0))], 10)
    dual_line(a1, a2, b1, b2, n=8, ms=20)
    touch_ids("touchEnd", [])
    check("twoswipe_third_finger", False, "第三")

    a1, a2, b1, b2 = begin("twoswipe")
    touch_ids("touchStart", [(1, a1), (2, b1)])
    page.locator("#reset").evaluate("(button)=>button.click()")
    touch_ids("touchEnd", [])
    prior_multi = page.evaluate("({passed:reports.at(-1).passed, reason:reports.at(-1).reason})")
    assert not prior_multi["passed"] and prior_multi["reason"] == "测试被重置"
    results.append(dict(layout=[width,height,dpr],case="twoswipe_reset_mid",expected_accept=False,verdict=prior_multi["reason"]))

    # Repeated two-finger cancel + recovery (3 rounds).
    for n in range(3):
        a1, a2, b1, b2 = begin("twoswipe")
        touch_ids("touchStart", [(1, a1), (2, b1)])
        touch_ids("touchCancel", [], 20)
        check("twoswipe_repeat_cancel_" + str(n), False, "取消")
        a1, a2, b1, b2 = begin("twoswipe")
        touch_ids("touchStart", [(1, a1), (2, b1)])
        dual_line(a1, a2, b1, b2, n=8, ms=15)
        touch_ids("touchEnd", [])
        check("twoswipe_repeat_recover_" + str(n), True)

    with page.expect_download() as ev: page.locator("#download").click()
    saved=json.loads(Path(ev.value.path()).read_text(encoding="utf8"))
    expected=results[initial_count:]
    assert len(saved["reports"])==len(expected)
    for r,test in zip(saved["reports"],expected):
        assert r["passed"]==test["expected_accept"] and r["source"]=="touch"
        assert r["events"][0]["type"]=="pointerdown"
        test["event_count"]=len(r["events"])
        if test["expected_accept"]:
            assert r["events"][-1]["type"]=="pointerup"
            is_multi = r["mode"] in ("pinch", "pinchin", "twoswipe")
            ids = {e["id"] for e in r["events"]}
            assert len(ids) == (2 if is_multi else 1)
            if is_multi:
                for pid in ids:
                    ptypes = [e["type"] for e in r["events"] if e["id"] == pid]
                    assert ptypes[0] == "pointerdown" and ptypes[-1] == "pointerup"
                    assert "pointermove" in ptypes
                if r["mode"] == "pinch":
                    assert r["scaleRatio"] is not None and r["scaleRatio"] >= 1.8
                elif r["mode"] == "pinchin":
                    assert r["scaleRatio"] is not None and 0 < r["scaleRatio"] <= 0.55
                else:
                    assert r["scaleRatio"] is None
        if r["mode"]=="drag":
            assert r["order"]==(["B","C","A"] if test["expected_accept"] else ["A","B","C"])
    assert not errors, errors
    page.close()


if __name__=="__main__":
    with sync_playwright() as pw:
        browser=pw.chromium.launch(channel="chrome")
        for config in [(390,844,3),(720,1050,2.5),(1050,720,2)]:
            run_layout(browser,*config)
        report=dict(engine="Chrome CDP synthetic touch",browser=browser.version,
                    date=datetime.now(timezone.utc).isoformat(),passed=len(results),cases=results)
        (root/"automation-results.json").write_text(json.dumps(report,ensure_ascii=False,indent=2)+"\n",encoding="utf8")
        print(f"{len(results)} cases passed across three viewports, including exported verdicts.")
        browser.close()
