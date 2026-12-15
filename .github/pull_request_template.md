## Wildfire Pull Request Checklist
- [ ] Summary of what changed and why.
- [ ] Verified clean Release build on Windows (`build_firedodo.ps1`).
- [ ] Verified TPV isolation tests (`python -m unittest scripts/tests/test_wildfire_tpv_isolation.py`).
- [ ] No proprietary third-party binaries or API keys introduced.
