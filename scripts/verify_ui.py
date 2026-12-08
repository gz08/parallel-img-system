"""Browser acceptance for the image workspace, cancellation and real experiments."""
import argparse
from pathlib import Path
from playwright.sync_api import sync_playwright, expect


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--url", default="http://127.0.0.1:8080")
    args = parser.parse_args()
    output = Path(__file__).resolve().parents[1] / "output" / "ui-review"
    output.mkdir(parents=True, exist_ok=True)
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(channel="msedge", headless=True)
        context = browser.new_context(viewport={"width": 1440, "height": 900}, locale="zh-CN", accept_downloads=True)
        page = context.new_page()
        errors = []
        page.on("pageerror", lambda error: errors.append(str(error)))
        page.on("dialog", lambda dialog: dialog.accept())
        page.goto(args.url)
        expect(page.locator("#loginView")).to_be_visible()
        assert "AF_UNIX" not in page.locator("body").inner_text()
        page.screenshot(path=str(output / "login.png"), full_page=True)
        page.locator("#loginUser").fill("admin")
        page.locator("#loginPass").fill("admin123")
        page.locator("#loginPass").press("Enter")
        expect(page.locator("#appView")).to_be_visible()
        expect(page.locator(".advanced-settings")).not_to_have_attribute("open", "")
        page.locator("#genSampleBtn").click()
        page.locator("#opSelect").select_option("gaussian_blur")
        page.locator(".advanced-settings summary").click()
        page.locator("#delayInput").fill("500")
        with page.expect_response(lambda response: response.url.endswith("/api/jobs") and response.request.method == "POST") as response:
            page.locator("#submitJobBtn").click()
        jid = response.value.json()["job_id"]
        expect(page.locator("#cancelJobBtn")).to_be_visible()
        page.locator("#cancelJobBtn").click()
        expect(page.locator("#canvasMeta")).to_contain_text("已取消", timeout=10000)
        expect(page.locator("#downloadResultLink")).to_be_hidden()
        expect(page.locator(f'.job-item[data-job-id="{jid}"]')).to_contain_text("已取消")
        print("[PASS] Login by Enter, explicit sample submission and confirmed cancellation", flush=True)

        page.locator("#delayInput").fill("0")
        with page.expect_response(lambda response: response.url.endswith("/api/jobs") and response.request.method == "POST") as response:
            page.locator("#submitJobBtn").click()
        completed_jid = response.value.json()["job_id"]
        expect(page.locator("#downloadResultLink")).to_be_visible(timeout=15000)
        with page.expect_download() as download:
            page.locator("#downloadResultLink").click()
        download.value.save_as(str(output / "ui-result.png"))
        assert (output / "ui-result.png").read_bytes().startswith(b"\x89PNG")
        page.locator("#tileHistory summary").click()
        page.locator("#tileSelect").select_option("0")
        expect(page.locator("#tileHistBody tbody tr")).to_have_count(1)
        expect(page.locator("#tileHistBody")).to_contain_text("成功")
        page.locator("#nav-workspace").focus()
        page.locator("#nav-workspace").press("ArrowRight")
        expect(page.locator("#nav-scheduler")).to_be_focused()
        expect(page.locator("#tab-scheduler")).to_be_visible()
        expect(page.locator("#workersTbody tr")).to_have_count(4)
        page.locator("#nav-scheduler").press("ArrowRight")
        expect(page.locator("#tab-osfs")).to_be_visible()
        with page.expect_response(lambda response: response.url.endswith("/api/admin/scheduler/benchmark"), timeout=30000) as response:
            page.locator("#runPolicyBenchBtn").click()
        assert response.value.ok and response.value.json()["mode"] == "real"
        expect(page.locator("#policyBenchTable tbody tr")).to_have_count(4)
        expect(page.locator("#runPolicyBenchBtn")).to_be_enabled()
        print("[PASS] Downloaded PNG, keyboard tile history, arrow-key tabs and actual four-policy experiment", flush=True)

        for width, height in [(1440, 900), (1024, 768), (768, 1024), (390, 844), (320, 780)]:
            page.set_viewport_size({"width": width, "height": height})
            for language in ["zh", "en"]:
                page.locator(f'.lang-btn[data-lang="{language}"]').click()
                for tab in ["workspace", "scheduler", "osfs"]:
                    page.locator(f"#nav-{tab}").click()
                    page.wait_for_timeout(260)
                    assert not page.evaluate("document.documentElement.scrollWidth > innerWidth"), f"Page overflow: {width}/{language}/{tab}"
                    unnamed = page.locator("input, select").evaluate_all("els => els.filter(el => el.getClientRects().length && !el.labels?.length && !el.getAttribute('aria-label')).map(el => el.id)")
                    assert not unnamed, unnamed
                    page.screenshot(path=str(output / f"{tab}-{language}-{width}.png"), full_page=True)
        page.set_viewport_size({"width": 1440, "height": 900})
        page.locator('.lang-btn[data-lang="zh"]').click()
        page.locator("#nav-workspace").click()
        page.reload()
        expect(page.locator("#canvasTitle")).to_contain_text(str(completed_jid))
        page.emulate_media(reduced_motion="reduce")
        page.locator("#nav-osfs").click()
        assert page.evaluate("getComputedStyle(document.querySelector('.tab-panel.active')).animationDuration") in ["1e-05s", "0.00001s", "0s"]
        assert not errors, errors
        print("[PASS] ZH/EN at 1440, 1024, 768, 390 and 320px; labels, URL state, reduced motion and no JavaScript errors", flush=True)
        browser.close()


if __name__ == "__main__":
    main()
